#include "Song.h"
#include "SectionLabels.h"
#include <algorithm>
#include <set>

namespace rocker {
using namespace juce;
namespace {
String fresh() {
    return Uuid().toString();
}
Clip portion(Clip c, Frame first, Frame last, Frame shift) {
    c.offset += first - c.position;
    c.length = last - first;
    c.position = first + shift;
    return c;
}
void shiftGroup(TakeGroup& group, Frame delta) {
    group.from += delta;
    group.to += delta;
    for (auto& attempt : group.attempts)
        for (auto& pass : attempt.clips)
            pass.position += delta;
}
Section sliceSection(const Section& source, Frame first, Frame last, int bars) {
    Section result{fresh(), source.name, source.colour, bars};
    for (const auto& c : source.clips) {
        Frame a = std::max(first, c.position), b = std::min(last, c.position + c.length);
        if (b > a)
            result.clips.push_back(portion(c, a, b, -first));
    }
    for (auto g : source.groups) {
        g.from = std::max(first, g.from);
        g.to = std::min(last, g.to);
        if (g.to <= g.from)
            continue;
        shiftGroup(g, -first);
        result.groups.push_back(std::move(g));
    }
    return result;
}
} // namespace
Frame Song::translate(Frame value, int fromBar, int toBar) const {
    auto beat = grid.beatAt(value);
    if (value == grid.beat(beat))
        return grid.beat(beat + Frame(toBar - fromBar) * grid.beats);
    return value - barFrame(fromBar) + barFrame(toBar);
}
int Song::startBar(int index) const {
    int bar = 0;
    for (int i = 0; i < index && i < (int)order.size(); ++i)
        bar += order[i].length;
    return bar;
}
int Song::occurrenceAt(int bar) const {
    for (int i = 0; i < (int)order.size() && bar >= 0; ++i) {
        if (bar < order[i].length)
            return i;
        bar -= order[i].length;
    }
    return -1;
}
bool Song::linked(int index) const {
    return isPositiveAndBelow(index, (int)order.size()) &&
           std::count_if(order.begin(), order.end(),
                         [&](const auto& o) { return o.section == order[index].section; }) > 1;
}
void Song::initOrder() {
    if (!order.empty())
        return;
    bars = std::max(bars, (int)(grid.beatAt(std::max<Frame>(0, end() - 1)) / grid.beats + 1));
    Section section{"s1", cs::verseName, "sloka", bars, clips, groups};
    sections.emplace(section.id, section);
    order.push_back({"i1", section.id, 0, bars});
    projectOrder();
}
void Song::projectOrder() {
    if (order.empty())
        return;
    clips.clear();
    groups.clear();
    int bar = 0;
    for (const auto& o : order) {
        const auto& section = sections.at(o.section);
        int start = bar;
        Frame at = barFrame(start), first = barFrame(o.crop);
        bar += o.length;
        Frame last = first + barFrame(bar) - at;
        for (const auto& c : section.clips) {
            Frame a = std::max(first, c.position), b = std::min(last, c.position + c.length);
            if (b <= a)
                continue;
            auto item = portion(c, a, b, at - first);
            item.id = o.id + "/" + c.id;
            clips.push_back(std::move(item));
        }
        for (auto g : section.groups) {
            auto begin = std::max(at, translate(g.from, o.crop, start));
            auto end = std::min(barFrame(bar), translate(g.to, o.crop, start));
            if (end <= begin)
                continue;
            g.id = o.id + "/" + g.id;
            shiftGroup(g, at - first);
            g.from = begin;
            g.to = end;
            groups.push_back(std::move(g));
        }
    }
    bars = bar;
}
bool Song::splitSection(int bar) {
    if (bar <= 0 || bar >= bars)
        return false;
    initOrder();
    int index = occurrenceAt(bar);
    if (index < 0)
        return false;
    const auto o = order[index];
    int left = bar - startBar(index);
    if (!left)
        return false;
    int cut = o.crop + left;
    const auto& source = sections.at(o.section);
    Frame point = barFrame(o.crop) + barFrame(bar) - barFrame(startBar(index));
    auto a = sliceSection(source, 0, point, cut);
    auto b = sliceSection(source, point, std::numeric_limits<Frame>::max(), source.bars - cut);
    b.name = cs::chorusName;
    b.colour = "refren";
    order[index] = {o.id, a.id, o.crop, left};
    order.insert(order.begin() + index + 1, {fresh(), b.id, 0, o.length - left});
    sections.emplace(a.id, a);
    sections.emplace(b.id, b);
    if (std::none_of(order.begin(), order.end(), [&](auto& v) { return v.section == o.section; }))
        sections.erase(o.section);
    projectOrder();
    return true;
}
bool Song::repeatSection(int index, int insert) {
    initOrder();
    if (!isPositiveAndBelow(index, (int)order.size()) || insert < 0 || insert > (int)order.size() ||
        bars > 1000000 - order[index].length)
        return false;
    auto copy = order[index];
    copy.id = fresh();
    order.insert(order.begin() + insert, copy);
    projectOrder();
    return true;
}
bool Song::detachSection(int index) {
    if (!linked(index))
        return false;
    auto copy = sections.at(order[index].section);
    copy.id = fresh();
    copy.name += " (2)";
    order[index].section = copy.id;
    sections.emplace(copy.id, copy);
    projectOrder();
    return true;
}
bool Song::resizeOccurrence(int index, int length) {
    if (!isPositiveAndBelow(index, (int)order.size()))
        return false;
    auto& o = order[index];
    if (length < 1 || length > sections.at(o.section).bars - o.crop ||
        bars - o.length > 1000000 - length || length == o.length)
        return false;
    o.length = length;
    projectOrder();
    return true;
}
void Song::extendOrder(Frame to) {
    if (order.empty())
        return;
    int current = startBar((int)order.size());
    int extra = int(grid.beatAt(std::max<Frame>(0, to - 1)) / grid.beats + 1) - current;
    if (extra <= 0)
        return;
    auto& last = order.back();
    auto& section = sections.at(last.section);
    if (!linked(int(order.size() - 1)) && last.crop + last.length == section.bars) {
        section.bars += extra;
        last.length += extra;
    } else {
        Section tail{fresh(), cs::endingName, "zaver", extra};
        sections.emplace(tail.id, tail);
        order.push_back({fresh(), tail.id, 0, extra});
    }
    bars = current + extra;
}
// Clip tools edit the audible timeline. Translate only their changed spans back
// to local source material, leaving cropped-away audio and other tracks intact.
void Song::commitClips() {
    if (order.empty())
        return;
    auto edited = std::move(clips);
    projectOrder();
    std::map<String, Clip> original, changed;
    for (const auto& c : clips)
        original.emplace(c.id, c);
    for (const auto& c : edited)
        changed.emplace(c.id, c);
    using Key = std::pair<String, String>;
    std::map<Key, std::vector<std::pair<Frame, Frame>>> removals;
    for (const auto& [id, c] : original) {
        auto it = changed.find(id);
        if (it != changed.end() && it->second == c)
            continue;
        int index = occurrenceAt((int)(grid.beatAt(c.position) / grid.beats));
        if (index < 0)
            continue;
        const auto& o = order[index];
        Frame a = c.position - barFrame(startBar(index)) + barFrame(o.crop);
        removals[{o.section, id.fromFirstOccurrenceOf("/", false, false)}].emplace_back(a, a + c.length);
    }
    for (auto& [key, ranges] : removals) {
        auto& local = sections.at(key.first).clips;
        auto it = std::find_if(local.begin(), local.end(),
                               [&](const auto& part) { return part.id == key.second; });
        if (it == local.end())
            continue;
        Clip source = *it;
        local.erase(it);
        std::sort(ranges.begin(), ranges.end());
        Frame cursor = source.position, end = cursor + source.length;
        auto preserve = [&](Frame a, Frame b) {
            if (b <= a)
                return;
            auto hidden = portion(source, a, b, 0);
            hidden.id = fresh();
            local.push_back(std::move(hidden));
        };
        for (auto [a, b] : ranges) {
            preserve(cursor, std::min(a, end));
            cursor = std::max(cursor, b);
        }
        preserve(cursor, end);
    }
    for (const auto& c : edited) {
        auto it = original.find(c.id);
        if (it != original.end() && it->second == c)
            continue;
        extendOrder(c.position + c.length);
        int bar = 0;
        for (const auto& o : order) {
            Frame at = barFrame(bar);
            bar += o.length;
            Frame a = std::max(at, c.position), b = std::min(barFrame(bar), c.position + c.length);
            if (b <= a)
                continue;
            auto item = portion(c, a, b, barFrame(o.crop) - at);
            auto& local = sections.at(o.section).clips;
            if (c.id.startsWith(o.id + "/"))
                item.id = c.id.substring(o.id.length() + 1);
            else
                item.id = c.id.containsChar('/') ? fresh() : c.id;
            if (std::find(local.begin(), local.end(), item) != local.end())
                continue;
            if (std::any_of(local.begin(), local.end(), [&](auto& old) { return old.id == item.id; }))
                item.id = fresh();
            local.push_back(std::move(item));
        }
    }
    projectOrder();
}
void Song::commitGroup(const TakeGroup& edited, Frame previousFrom, Frame previousTo) {
    if (previousFrom < 0)
        previousFrom = edited.from;
    if (previousTo < 0)
        previousTo = edited.to;
    std::vector<TakeGroup> changes;
    for (auto& peer : groups) {
        if (peer.id != edited.id && peer.sameSession(edited)) {
            auto copy = peer;
            copy.active = peer.correspondingAttempt(edited, edited.active);
            for (size_t i = 0; i < edited.attempts.size(); ++i)
                if (int j = peer.correspondingAttempt(edited, int(i + 1)))
                    copy.attempts[size_t(j - 1)].discarded = edited.attempts[i].discarded;
            changes.push_back(std::move(copy));
            continue;
        }
        // Stacked recordings can share their edges. Each keeps its own choice.
        if (peer.id != edited.id && peer.track == edited.track)
            continue;
        if (peer.from != previousFrom || peer.to != previousTo ||
            (!linkedTrack(peer.track, edited.track) && !peer.sameSession(edited)) || peer.attempts.size() != edited.attempts.size())
            continue;
        auto copy = peer;
        copy.active = edited.active;
        copy.from = edited.from;
        copy.to = edited.to;
        for (size_t i = 0; i < copy.attempts.size(); ++i)
            copy.attempts[i].discarded = edited.attempts[i].discarded;
        if (copy.id != edited.id)
            changes.push_back(std::move(copy));
    }
    changes.push_back(edited);
    for (auto& change : changes)
        commitSingleGroup(change);
}
void Song::commitSingleGroup(const TakeGroup& edited) {
    for (auto& peer : groups)
        if (peer.id == edited.id) {
            peer = edited;
            break;
        }
    for (int i = 0; i < (int)order.size(); ++i) {
        const auto& o = order[i];
        for (auto& g : sections.at(o.section).groups) {
            if (edited.id != o.id + "/" + g.id)
                continue;
            auto update = edited;
            update.id = g.id;
            Frame local = barFrame(o.crop), at = barFrame(startBar(i));
            shiftGroup(update, local - at);
            update.from = translate(edited.from, startBar(i), o.crop);
            update.to = translate(edited.to, startBar(i), o.crop);
            if (update.from == local)
                update.from = std::min(g.from, local);
            Frame end = barFrame(o.crop + o.length);
            if (update.to == end)
                update.to = std::max(g.to, end);
            g = std::move(update);
            projectOrder();
            return;
        }
    }
}
std::vector<Clip> Song::heard(const String& track, Frame from, Frame to) const {
    std::vector<Clip> result;
    auto part = [](Clip c, Frame a, Frame b, std::vector<Clip>& list) {
        a = std::max(a, c.position);
        b = std::min(b, c.position + c.length);
        if (b > a)
            list.push_back(portion(std::move(c), a, b, 0));
    };
    for (const auto& clip : clips)
        if (clip.track == track)
            part(clip, from, to, result);
    for (const auto& group : groups) {
        if (group.track != track || !isPositiveAndBelow(group.active - 1, (int)group.attempts.size()) ||
            group.from >= to || group.to <= from)
            continue;
        std::vector<Clip> kept;
        for (const auto& clip : result) {
            part(clip, from, group.from, kept);
            part(clip, group.to, to, kept);
        }
        for (const auto& clip : group.attempts[size_t(group.active - 1)].clips)
            part(clip, std::max(from, group.from), std::min(to, group.to), kept);
        result = std::move(kept);
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const Clip& a, const Clip& b) { return a.position < b.position; });
    return result;
}
bool Song::occupied(const String& track, Frame from, Frame to) const {
    auto touches = [&](const auto& item, Frame a, Frame b) { return item.track == track && a < to && b > from; };
    return std::any_of(clips.begin(), clips.end(),
                       [&](const Clip& c) { return touches(c, c.position, c.position + c.length); }) ||
           std::any_of(groups.begin(), groups.end(),
                       [&](const TakeGroup& g) { return touches(g, g.from, g.to); });
}
bool Song::addRecording(Clip pass, Frame start, Frame created, const String& recordingId,
                        const Song& before) {
    const auto passEnd = [&] { return pass.position + pass.length; };
    const auto kit = before.members(pass.track);
    auto repeats = [&](Frame from, Frame to) {
        std::set<String> seen;
        for (int i = 0; i < (int)order.size(); ++i) {
            const Frame at = barFrame(startBar(i)), end = barFrame(startBar(i) + order[i].length);
            if (at < to && end > from && !seen.insert(order[i].section).second)
                return true;
        }
        return false;
    };
    // The end of the previous phrase or the start of the next one is an edge, not another attempt.
    const Frame bar = barFrame(1);
    bool grouped = false, another = false;
    for (const auto& id : kit) {
        for (const auto& group : before.groups)
            grouped |= group.track == id && group.from < passEnd() && group.to > start;
        for (const auto& clip : before.clips) {
            const Frame shared = std::min(passEnd(), clip.position + clip.length) -
                                 std::max(pass.position, clip.position);
            if (clip.track == id && shared > 0)
                another |= shared > bar || shared * 2 > std::min(pass.length, clip.length);
        }
    }
    if (!grouped && !another) {
        auto edited = std::move(clips);
        clips.clear();
        for (auto clip : edited) {
            const Frame end = clip.position + clip.length;
            if (clip.track == pass.track && clip.position < passEnd() && end > pass.position) {
                if (clip.position < pass.position)
                    clip.length = pass.position - clip.position;
                else
                    pass.length = clip.position - pass.position;
            }
            clips.push_back(std::move(clip));
        }
        if (pass.length <= 0)
            return false;
        extendOrder(passEnd());
        if (!repeats(pass.position, passEnd())) {
            clips.push_back(std::move(pass));
            commitClips();
            return true;
        }
        // A linked section plays one recording. Its first pass is heard, the next ones wait as attempts.
        std::map<String, SparseSet<Frame>> covered;
        std::vector<std::pair<Clip, String>> later;
        for (int i = 0; i < (int)order.size(); ++i) {
            const auto& o = order[i];
            const int first = startBar(i);
            const Frame a = std::max(barFrame(first), pass.position);
            const Frame b = std::min(barFrame(first + o.length), passEnd());
            if (b <= a)
                continue;
            auto& existing = covered[o.section];
            const Range<Frame> local{translate(a, first, o.crop), translate(b, first, o.crop)};
            SparseSet<Frame> missing;
            missing.addRange(local);
            for (const auto& range : existing.getRanges())
                missing.removeRange(range);
            for (const auto& range : missing.getRanges()) {
                const Frame from = std::max(a, translate(range.getStart(), o.crop, first));
                const Frame to = std::min(b, translate(range.getEnd(), o.crop, first));
                if (to > from) {
                    clips.push_back(portion(pass, from, to, 0));
                    clips.back().id = fresh();
                }
            }
            if (missing.getTotalRange() != local || missing.getNumRanges() != 1)
                later.emplace_back(portion(pass, a, b, 0), o.section);
            existing.addRange(local);
        }
        commitClips();
        for (size_t i = 0; i < later.size(); ++i) {
            const auto& [clip, section] = later[i];
            const auto family = recordingId + "/" + section;
            if (!addAttempt(clip, clip.position, clip.position + clip.length, created, false, family,
                            recordingId + "#" + String((int)i + 2)))
                return false;
            for (auto& group : sections.at(section).groups)
                if (group.track == pass.track && group.retakeFamily == family)
                    group.active = 0;
        }
        projectOrder();
        return true;
    }
    // Recording again from the same place continues one list of attempts.
    String family;
    Frame reach = passEnd();
    bool same = false, foreign = false;
    for (const auto& group : before.groups) {
        if (!kit.contains(group.track) || group.from >= passEnd() || group.to <= start)
            continue;
        foreign |= group.retakeFamily.isEmpty() || (family.isNotEmpty() && family != group.retakeFamily);
        family = group.retakeFamily;
        same |= std::abs(group.from - start) <= 2;
    }
    if (!foreign && same)
        for (const auto& group : before.groups)
            if (group.retakeFamily == family)
                reach = std::max(reach, group.to);
    if (foreign || !same || repeats(start, reach))
        return addAttempt(std::move(pass), start, passEnd(), created, false, "r-" + recordingId, recordingId);

    const auto previous = before.heard(pass.track, start, reach);
    const Frame recorded = passEnd();
    const auto track = pass.track;
    if (!addAttempt(std::move(pass), start, reach, created, false, family, recordingId))
        return false;
    auto keep = [&](Attempt& attempt, Frame from, Frame to) {
        for (const auto& clip : previous) {
            const Frame a = std::max(from, clip.position), b = std::min(to, clip.position + clip.length);
            if (b > a) {
                attempt.clips.push_back(portion(clip, a, b, 0));
                attempt.clips.back().id = fresh();
            }
        }
    };
    std::vector<TakeGroup> changes;
    for (const auto& group : groups) {
        if (group.track != track || group.retakeFamily != family || group.from >= reach || group.to <= start)
            continue;
        auto update = group;
        // Past the end of the new pass the track continues as it did before.
        keep(update.attempts.back(), std::max(recorded, group.from), group.to);
        const auto old = std::find_if(before.groups.begin(), before.groups.end(),
                                      [&](const TakeGroup& g) { return g.id == group.id; });
        if (old != before.groups.end() && old->to < group.to)
            for (size_t i = 0; i + 1 < update.attempts.size(); ++i)
                keep(update.attempts[i], old->to, group.to);
        changes.push_back(std::move(update));
    }
    for (const auto& change : changes)
        commitSingleGroup(change);
    return true;
}
bool Song::removeTrack(const String& id) {
    if (std::erase_if(tracks, [&](const Track& t) { return t.id == id; }) == 0)
        return false;
    auto strip = [&](std::vector<Clip>& material, std::vector<TakeGroup>& attempts) {
        std::erase_if(material, [&](const Clip& c) { return c.track == id; });
        std::erase_if(attempts, [&](const TakeGroup& g) { return g.track == id; });
    };
    strip(clips, groups);
    for (auto& [key, section] : sections)
        strip(section.clips, section.groups);
    return true;
}
bool Song::moveTrack(int from, int to) {
    if (from == to || !isPositiveAndBelow(from, (int)tracks.size()) || !isPositiveAndBelow(to, (int)tracks.size()))
        return false;
    auto track = std::move(tracks[size_t(from)]);
    tracks.erase(tracks.begin() + from);
    tracks.insert(tracks.begin() + to, std::move(track));
    return true;
}
} // namespace rocker
