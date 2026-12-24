#pragma once
#include "storage/Settings.h"
#include "storage/ProjectFiles.h"
#include "Tokens.h"
#include "engine/Creative.h"
#include "Icons.h"
#include "song/Edit.h"
#include <functional>
#include <deque>
#include <future>
#include "engine/Export.h"
#include "engine/Import.h"
#include "storage/Ideas.h"

namespace rocker {
enum class Page {
    home,
    device,
    tone,
    inputs,
    live,
    amp,
    tuner,
    diagnostics,
    customTuning,
    metronome,
    ideas,
    drums,
    midi,
    newProject,
    project,
    trackSettings,
    rescue,
    remap,
    tools
};
enum ButtonStyle {
    plain, primary, recording, newSong, clipButton, tunerButton, selected,
    railIdle, railCurrent, roundIdle, roundPlay, roundRecord, roundRecording, pillOff, pillOn,
    armActive, muteActive, soloActive, transportPlay, transportRecord, trackTitle, soundLink
};
class Theme final : public juce::LookAndFeel_V4 {
  public:
    Theme();
    bool applyAppearance(Appearance, bool systemDark);
    bool isDark() const { return dark; }
    juce::Colour colour(style::Ink ink) const { return ink.get(dark); }
    int controlRadius() const { return dark ? style::graphiteRadius : style::porcelainRadius; }
    juce::Font font(float size, bool mono = false, bool bold = false) const;
    juce::Font getPopupMenuFont() override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    void drawComboBox(juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;

  private:
    void setDark(bool);
    bool dark = true;
    juce::Typeface::Ptr regular, heavy, digits;
};
class ThemedEditor final : public juce::TextEditor {
    void lookAndFeelChanged() override;
};
class Guide;
class Studio final : public juce::Component,
                     public juce::FileDragAndDropTarget,
                     private juce::DarkModeSettingListener,
                     private juce::Timer,
                     private juce::AsyncUpdater {
  public:
    Studio(DeviceSystem&, juce::File, juce::File songLibrary = {});
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    ~Studio() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void filesDropped(const juce::StringArray&, int, int) override;
    std::function<void()> scaleChanged;
    // Calls quit at once, or after the musician decides about unsaved notes.
    void requestClose(std::function<void()> quit);
    int scalePercent() const { return Settings::scales[settings.interfaceScale]; }
    Page currentPage() const { return page; }
    juce::StringArray layoutErrors() const;
    const juce::String& statusText() const { return message; }
    const Theme& theme() const { return skin; }

  private:
    using Rect = juce::Rectangle<int>;
    using Handler = std::function<void()>;
    struct Line {
        juce::String value;
        Rect bounds;
        juce::Font font;
        style::Ink ink;
        bool right;
    };
    Theme skin;
    std::unique_ptr<Guide> guide;
    void openGuide(bool firstSteps = false);
    juce::String guideTopic() const;
    int songTemplate = 0;
    bool gapClick = false, autoSilence = false, autoStarted = false, learnMarker = false;
    Frame armedAt = 0;
    std::shared_ptr<IdeaInput> waiting;
    struct ToolState {
        int tab = 0, group = 0, first = 0, second = 1, width = 80, cut = 50;
        int genre = 0, intensity = 85, human = 15, midiClip = 0, hit = 0, pad = 0, velocity = 100;
        int ampA = 1, ampB = 3, sag = 30, bias = 15, wet = 100, mixVersion = 0, mistake = 0;
        juce::String chord, lyric, bar = "1", tick = "0";
        juce::File cabinet, effect;
        std::map<int, int> joins;
    } tools;
    std::unique_ptr<Audition> listening;
    std::future<std::unique_ptr<Audition>> rendering;
    std::future<BackupResult> backingUp;
    juce::String backupState, renderedName;
    double nextBackup = 0;
    Frame renderedAt = 0;
    bool acceptRender = false;
    void toolsPage(Rect);
    void toolTick();
    void stopAudition();
    void renderTool(Render mode);
    void chooseToolFile(int kind);
    bool applyTool(Song, juce::String);
    void addRender(const juce::AudioBuffer<float>&);
    void backup(bool automatic = false);
    void loadCue(int bar);
    juce::ComboBox appearanceSelector;
    void darkModeSettingChanged() override;
    void updateAppearance();
    std::unique_ptr<Ideas> ideas;
    std::unique_ptr<IdeaRecording> ideaRecording;
    std::unique_ptr<Performance> ideaPreview;
    AudioLibrary ideaAudio;
    juce::File previewCache;
    struct PreviewSource {
        Song song;
        AudioLibrary audio;
        juce::File temp;
        juce::String id;
        int rate = 0;
        bool ok = false, tap = false;
    };
    std::future<PreviewSource> preparingPreview;
    bool acceptPreview = false;
    void finishPreview();
    juce::String ideaId, ideaFilter, ideaNote;
    Idea capturedIdea;
    bool starsOnly = false, tapping = false, ideaClick = false, ideaRhythm = false;
    double ideaTempo = 112;
    int ideaBeats = 4, ideaUnit = 4;
    std::vector<Frame> taps;
    std::unique_ptr<Performance> ideaMetronome;
    std::map<juce::String, Rect> ideaWaves;
    std::deque<float> recentInput;
    Rect ideaTrace;
    std::future<bool> savingIdea;
    int ideaOffset = 0;
    bool importAtCursor = false;
    std::unique_ptr<juce::FileChooser> importChooser;
    std::future<std::optional<Asset>> importing;
    juce::File importProject;
    juce::String importName;
    Frame importPosition = 0;
    const Idea* pickedIdea() const;
    void ideaPage(Rect);
    void chooseIdea(const Idea&);
    juce::String pendingIdeaRemoval;
    void ideaHome(Rect);
    void startIdea(bool retrospective);
    void stopIdea();
    void ideaTick();
    void stopPreview();
    void playIdea(bool tap);
    void tapIdea();
    void makeIdeaSong();
    void paintIdeas(juce::Graphics&);
    void chooseImport();
    void beginImport(const juce::File&);
    void finishImport();
    void enableInsurance();
    DeviceSystem& devices;
    juce::File settingsFile;
    Settings settings;
    Connection link;
    Page page;
    juce::OwnedArray<juce::Component> controls;
    std::vector<Line> textLines;
    std::vector<Rect> panels;
    juce::Viewport viewport;
    juce::Component rows;
    juce::String message;
    int answer = -1;
    bool played = false, laptop = false;
    std::vector<std::uint32_t> activityBeforePluck;
    int detectionTicks = 0;
    void identifyGuitar();
    DrumSetup drumDraft;
    juce::StringArray hitPorts;
    std::vector<float> hitLevels;
    bool hitMeasured = false, pedalLearning = false;
    int drumIndex = 0;
    bool offerDistant = false, wasFullscreen = false;
    int heldTransportKey = 0;
    bool keyStateChanged(bool) override;
    juce::Array<juce::MidiDeviceInfo> midiPorts;
    juce::String activeMidi, keyboardMidi;
    enum class KeyFile { load, save, track, instrument };
    struct Roll {
        PianoPart part, saved;
        juce::String clip;
        bool changed() const { return part.notes != saved.notes || part.controls != saved.controls; }
        Frame origin = 0, pageStart = 0;
        int selected = -1, low = 48, division = 16;
        bool resizing = false;
        KeyNote original;
        Rect grid;
        juce::Point<int> down;
        std::deque<PianoPart> previous;
        void remember();
    };
    std::optional<Roll> roll;
    Handler pendingClose;
    void finishClose();
    std::vector<InstrumentParameter> keyParameters;
    int keyParameter = 0, parameterValue = 0;
    juce::String keyParameterTrack;
    void addKeyboard();
    void keyboardInspector(Rect);
    bool setKeySound(KeySound);
    void chooseKeyFile(KeyFile);
    bool storePart(const PianoPart&, Frame, juce::String clip);
    void openRoll(juce::String clip = {});
    void rollPage(Rect);
    void paintRoll(juce::Graphics&);
    void rollDown(const juce::MouseEvent&);
    void rollDrag(const juce::MouseEvent&);
    void rollUndo();
    void rollDelete();
    Frame rollUnit() const;
    Frame rollSpan() const;
    Rect noteBounds(const KeyNote&) const;
    juce::String keyClipAt(Frame) const;
    juce::String midiPort(const Track& track) const {
        return track.kind == "keys" ? keyboardMidi : activeMidi;
    }
    int learningPad = -1;
    std::map<int, int> learningMap;
    void refreshMidi();
    void midiPage(Rect);
    void pollMidi();
    void compareMidi();
    std::vector<Track> audioDrumTracks() const;
    void resetDrums();
    void finishHits();
    void drumPage(Rect);
    std::vector<Track> drumTracks() const;
    void defaultMonitor();
    void handleAsyncUpdate() override;
    void timerCallback() override;
    void rebuild();
    void show(Page);
    void persist();
    void finish();
    void refresh(bool);
    void status(juce::String);
    void makeHome(Rect);
    void deviceStatus(Rect);
    std::vector<std::pair<Rect, style::Ink>> homePreview;
    int recentOffset = 0;
    void navigation(Rect);
    void workspaceModes(Rect);
    void scaleSelector(Rect);
    bool focusedRecording() const;
    style::Ink trackInk(int) const;
    Icon trackIcon(int) const;
    Reading trackSignal(const Track&) const;
    Rect signalBounds;
    void paintSignal(juce::Graphics&);
    void paintWorkspace(juce::Graphics&);
    void projectTransport(Rect);
    void paintTransport(juce::Graphics&);
    void openTempoSettings();
    void openMetronome();
    void metronomePage(Rect);
    void paintMetronome(juce::Graphics&);
    void stopMetronome();
    void startMetronome();
    void toggleMetronome();
    juce::String metronomeHint() const;
    void toggleSongClick();
    void changeMetroTempo(double, bool rebuild = true);
    void tapMetronome();
    void playInspector(Rect);
    void projectTrack(int, Rect);
    void selectProjectTrack(int);
    void makeWizard(Rect);
    void devicePage(Rect);
    void tonePage(Rect);
    void inputPage(Rect);
    void text(juce::String, Rect, int size = style::body, style::Ink colour = style::chalk,
              bool mono = false, bool bold = false, bool right = false);
    juce::Button* button(const juce::String&, Rect, Handler, int look = plain, juce::String key = {},
                         Icon icon = Icon::none, juce::String visible = {});
    void combo(const juce::String&, Rect, const juce::StringArray&, int selected,
               std::function<void(int)> change, bool mono = false);
    void choose(DeviceChoice, bool refreshCalibration = false);
    juce::File libraryRoot, projectDir, diagnosticDir;
    Song song, diagnosticSong;
    AudioLibrary library;
    ViewState view;
    std::unique_ptr<Performance> performance;
    juce::String draftTitle, draftTempo = "112", draftTrack;
    int draftBeats = 4, draftUnit = 4, draftKind = 0, draftPort = 0, draftChannels = 1;
    bool editingTempo = false, diagnosing = false;
    int projectMonitor = 0, previousMonitor = 1;
    bool monitorHelpOpen = false;
    void monitorHelp(Rect&);
    double lastTap = 0, lastArchive = 0;
    Rect timelineArea, ruler, sectionStrip;
    Rect navigationBounds, workspaceHeading, transportBounds, transportPosition, transportInfo;
    Rect inspectorBounds, cueBounds;
    Rect metroBeats;
    Page metroReturn = Page::home;
    BeatGrid metroGrid;
    int metroGuide = 0;
    bool metroForSong = false, metroCountIn = true, metroTapping = false;
    std::vector<double> metroTaps;
    std::unique_ptr<Performance> metronome;
    int selectedOccurrence = -1, cutBar = 0, targetBar = 0;
    bool askingRepair = false, copyingSection = false, askingLoop = false;
    juce::String sectionDraft;
    enum class TapeAction { split, repeat, detach, restore, resize, name, colour, move };
    void selectOccurrence(int);
    void tapeAction(TapeAction, int value = 0);
    void sectionDeck(Rect);
    void drawSections(juce::Graphics&);
    void sectionDown(const juce::MouseEvent&);
    void confirmRepair(bool independent);

    std::vector<Rect> lanes;
    int firstTrack = 0;
    bool pendingModeReveal = false;
    std::map<juce::String, std::deque<std::pair<Frame, float>>> liveWaves;
    bool soundDeckOpen = false, namingPreset = false;
    juce::String presetDraft;
    juce::Component::SafePointer<juce::Button> soundBadge;
    double pendingSoundSave = 0;
    void openTrackSound(int index);
    void voiceSoundDeck(Rect);
    void trackSoundDeck(Rect);
    void applyTrackSound(bool recall);
    void newProject();
    void openProject(juce::File);
    void finishProject();
    bool saveView();
    juce::String missingPorts(const Track&) const;
    void bindInput(const Track&);
    void initializeInputs();
    static juce::String endpoint(const DeviceChoice&);
    int singleRemap = -1;
    void projectPage(Rect);
    void paintProject(juce::Graphics&);
    enum class TakeAction { normal, listen, repeat };
    struct SavedTake {
        Span audio, selection;
        juce::StringArray tracks, assets;
        std::map<juce::String, juce::String> attempts;
        juce::String family, track, confirmation;
        Frame start = 0, previousEnd = 0;
        int number = 1;
        bool loop = false;
    };
    std::optional<SavedTake> savedTake;
    bool savedTakeAvailable() const;
    void rememberTake(const Performance&, size_t firstAsset);
    void takeActions(Rect&);
    void runTakeAction(TakeAction);
    void startProject(bool, bool repair = false, TakeGroup* auditionGroup = nullptr, bool looping = false,
                      TakeAction action = TakeAction::normal);
    void startRepair(bool looping = false);
    void selectKitAttempt(Playback&, const TakeGroup&, int);
    void audition(TakeGroup&);
    void chooseAttempt(bool keep);
    void discardAttempt();
    bool comparing = false;
    int preview = -1;
    juce::String previewGroup;
    void attemptDeck(TakeGroup&, Rect);
    void stopFromTransport();
    void stopProject(bool automatic = false);
    void projectTick();
    static juce::String limit(const juce::Font&, juce::String, int width);
    void mixMode(bool exportPanel);
    void mixPage(Rect);
    void exportPage(Rect);
    void paintMix(juce::Graphics&);
    void toggleMix(int index, bool solo);
    void appendFaderLayoutErrors(juce::StringArray&) const;
    void mixSlider(const juce::String&, Rect, float initial, bool pan, std::function<void(float)>);
    void seekMix(Frame);
    bool louderExport = false;
    bool mixInspectorCollapsed = false;
    std::optional<LoudnessReading> lastLoudness;
    void beginExport();
    void pollExport();
    std::unique_ptr<juce::FileChooser> fileChooser;
    struct FileResult {
        juce::File song;
        bool ok = false;
        PackageIssue issue;
    };
    std::future<FileResult> fileTask;
    // Long keyboard parts render outside the interface thread and join the library when ready.
    std::future<AudioLibrary> preparingKeys;
    bool loadAudio(AudioLibrary&, const Song&);
    void pollKeys();
    bool busy() const { return fileTask.valid() || preparingKeys.valid(); }
    bool confirmClean = false;
    int remapIndex = 0;
    std::vector<juce::StringArray> remapped;
    void fileOptions(Rect&);
    void choosePack(bool open);
    void startPackage(bool, juce::File);
    void chooseLibrary();
    void pollFiles();
    void cleanProject();
    void remapPage(Rect);
    void beginRemap(int onlyTrack = -1);
    void saveReport();
    juce::String rigReport() const;
    void findClick();
    Rect stereoMeter, mixReadout;
    std::vector<Rect> trackMeters;
    Playback::Meter lastMeter;
    MixFile delivered;
    juce::File deliveringProject;
    std::future<MixFile> delivery;
    std::unique_ptr<juce::FileChooser> clickChooser;
    std::future<std::optional<bool>> clickCheck;
    Delivery format = Delivery::wave24;
    bool exporting = false, selectedRange = false;
    juce::String soloNames() const;
    void saveSong(juce::String action = {});
    bool writeSong(const Song&, const juce::String& action);
    bool saveAttempt(const TakeGroup&, const juce::String& action);
    EditHistory history;
    Fragment clipboard;
    juce::Array<juce::File> versions;
    int versionIndex = 0;
    bool browsingVersions = false;
    Frame anchorBar = 0;
    enum class Drag { none, move, left, right, bars, takeLeft, takeRight, tapeEdge, tapeMove };
    bool canDropClip() const;
    int dropTrack = -1;
    bool copyClip = false;
    int sectionInsertion() const;
    Drag drag = Drag::none;
    Frame grabOffset = 0, dragTarget = 0;
    juce::Point<int> pointer;
    bool dragged = false;
    double lastPan = 0;
    enum class EditOp { split, copy, paste, erase, repeat, move, trimLeft, trimRight };
    Span selection() const { return {view.selectionStart, view.selectionEnd}; }
    void pick(Span, juce::String clip = {});
    void editMode(bool);
    void editOp(EditOp);
    void undo(bool forward);
    void editDeck(Rect);
    void versionsDeck(Rect);
    void showVersions();
    void restoreVersion();
    void normalizeSelection();
    void reveal(Frame);
    int visibleBars() const;
    Frame firstBar() const;
    Frame frameAt(int x) const;
    int pixelAt(Frame) const;
    void selectBar(Frame, bool extend);
    void editMouseDown(const juce::MouseEvent&);
    void paintEditOverlay(juce::Graphics&);
    void paintOverChildren(juce::Graphics&) override;
    bool editKey(const juce::KeyPress&);
    juce::String selectedTrack() const;

    void editTrack(bool);
    bool confirmTrackRemoval = false;
    void trackOrderActions(Rect&);
    void moveSelectedTrack(int step);
    void removeSelectedTrack();
    void configureSongMonitor();
    bool testingLoad = false;
    int trialAmps = 8, initialXruns = -1;
    void startLoadTrial();
    void finishLoadTrial(Performance&);
    void syncTest();
    void finishSync(Performance&);
    void field(const juce::String&, Rect, juce::String&);
    Frame playPosition() const;
    void toggleDistant();
    Page tunerReturn = Page::home;
    int measurementInput = 0, guitarSource = 0, primaryInput = 0, secondaryInput = 1, presetIndex = 1;
    bool hearSecond = false;
    AmpParameters sound = presets[1];
    std::vector<Tuning> tunings;
    int tuningIndex = 0, targetString = -1, nearestString = 0, stableString = -1;
    double stableTime = 0, readingHz = 0, cents = 0;
    double lastVoiced = 0, needleCents = 0;
    std::vector<bool> confirmed;
    juce::String customName, customNotes;
    Rect needleArea, tunerArea, tunerNote, tunerHint, inputBar, outputBar, routeSymbol;
    std::vector<Rect> tunerTiles;
    enum class Readout { inputLevel, level, cpu, metroHint, keyPitch };
    std::map<Readout, std::size_t> dynamicLines;
    void livePages(Rect);
    void playPanel(Rect);
    void ampPanel(Rect);
    void tunerPanel(Rect);
    void paintTuner(juce::Graphics&);
    void diagnosticPanel(Rect);
    void customPanel(Rect);
    void pollLive();
    void resetRoute();
    void resetTuning();
    void changeMonitor(int);
    void toggleTuner();
    int heardInput() const;
    juce::StringArray inputNames() const;
    int listeningDelaySamples() const;
    juce::String latencyLabel() const;
    void dynamicText(Readout, juce::String, Rect, int, bool);
    void setReadout(Readout, const juce::String&);
    void fader(const juce::String&, Rect, int, int, int, const juce::String&, std::function<void(int)>);
};
} // namespace rocker
