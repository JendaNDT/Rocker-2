#pragma once
#include "song/Edit.h"
#include <set>
namespace rocker {
struct PackageIssue {
    juce::String document, missingAsset;
};
bool packSong(const juce::File& project, const juce::File& target, PackageIssue* issue = nullptr);
std::optional<juce::File> unpackSong(const juce::File& package, const juce::File& library,
                                     PackageIssue* issue = nullptr);
enum class BackupResult { failed, saved, unchanged };
// Automatic copies skip an unchanged song and keep only the newest ones of the same project.
BackupResult backupSong(const juce::File& project, const juce::File& folder, bool automatic,
                        juce::Time now = juce::Time::getCurrentTime(), int keep = 10);
// Copies a partly unreadable song document next to it. Returns nothing when the copy fails.
juce::File keepOriginalSong(const juce::File& project);
bool syncedFolder(const juce::File&);
std::set<juce::String> usedAudio(const Song&);
juce::Array<juce::File> unusedAudio(const Song&, const juce::File&, const EditHistory&);
int trashAudio(Song&, const juce::File&, EditHistory&, const std::function<bool(const juce::File&)>&);
} // namespace rocker
