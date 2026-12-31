#pragma once

#include "MediaTools/LinkImporter.h"
#include "MediaTools/Mp3Converter.h"
#include "Theme.h"

#include <juce_data_structures/juce_data_structures.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace nbridge
{
class MediaJobService;

class TextLink final : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    TextLink() = default;

    void setText (const juce::String& newText, juce::Justification newJustification = juce::Justification::centredLeft);
    const juce::String& getText() const { return text; }
    // When enabled, only the drawn text reacts to clicks/hover; the empty
    // padding around a right-aligned label stays transparent to the mouse.
    void setClickableTextOnly (bool shouldBeTextOnly);
    bool hitTest (int x, int y) override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void()> onClick;

private:
    juce::Rectangle<int> getTextBounds() const;

    juce::String text;
    juce::Justification justification { juce::Justification::centredLeft };
    bool hovering = false;
    bool textOnlyClick = false;
};

class BitrateSelector final : public juce::Component,
                              public juce::SettableTooltipClient
{
public:
    BitrateSelector();

    void setValue (int kbps);
    int getValue() const noexcept { return value; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void (int)> onChange;

private:
    static constexpr int options[4] { 128, 192, 256, 320 };
    int value = 192;
    int hoverIndex = -1;
};

class DropZone final : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       public juce::SettableTooltipClient
{
public:
    DropZone();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    std::function<void (const juce::Array<juce::File>&)> onFiles;
    std::function<void()> onBrowse;

private:
    bool dragging = false;
    bool hovering = false;
};

class LinkTextEditor final : public juce::TextEditor
{
public:
    LinkTextEditor();
    void paint (juce::Graphics&) override;
};

// The download result is a heading plus a saved path. juce::Label skips the
// fitted-text scaling/ellipsis path when the text contains a newline (JUCE
// createFittedText returns early), which let long paths run past the section.
// This label draws the two logical lines itself, each fitted to the width.
class ResultLabel final : public juce::Label
{
public:
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    juce::String diagnostic;
};

// One entry of a result list. Both Link Import (downloaded files) and
// MP4 to MP3 (the conversion queue) describe their rows with this, so the two
// sections look and behave exactly the same.
struct FileEntry
{
    enum class Kind { finished, waiting, converting, failed, cancelled };

    int id = 0;                 // stable per entry (job id / hash of the path)
    Kind kind = Kind::finished;
    juce::File file;            // real file; the drag source once finished
    juce::String name;          // shown name (empty = file name)
    juce::String statusLabel;   // "Saved" / "Converted" for finished entries
    juce::String detail;        // status text of unfinished entries
    int64_t sizeBytes = 0;
    double progress = 0.0;      // 0..1 while converting

    bool operator== (const FileEntry& other) const
    {
        return id == other.id && kind == other.kind && file == other.file && name == other.name
            && statusLabel == other.statusLabel && detail == other.detail
            && sizeBytes == other.sizeBytes && progress == other.progress;
    }
};

// A compact row. It is not a panel: it lives directly inside its section and
// only paints a subtle hover highlight. Finished rows start a real Windows OLE
// file drag with the real path (never a copy, never a placeholder). Every row
// has its own X that removes only this entry from the list (the file on disk
// is never deleted).
class FinishedFileRow final : public juce::Component,
                              public juce::SettableTooltipClient
{
public:
    FinishedFileRow();

    void setEntry (const FileEntry& newEntry);
    const FileEntry& getEntry() const noexcept { return entry; }
    const juce::File& getFile() const noexcept { return entry.file; }
    bool hasFile() const noexcept { return entry.file != juce::File(); }
    bool canStartDrag() const noexcept;
    bool canModify() const noexcept { return ! dragging; }
    bool isHovering() const noexcept { return hovering; }
    bool isDragging() const noexcept { return dragging; }
    bool isRemoveHovered() const noexcept { return hoveredControl == Control::remove; }
    juce::String getDisplayedName() const;
    juce::Rectangle<int> getRemoveBounds() const;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    std::function<void()> onRemove;

private:
    enum class Control { none, remove };

    Control controlAt (juce::Point<int> position) const;
    void beginExternalDrag();
    void refreshCursorAndTooltip();

    FileEntry entry;
    bool fileExists = false;
    int64_t lastExistenceCheck = 0;
    bool hovering = false;
    bool dragging = false;
    bool dragArmed = false;
    Control hoveredControl = Control::none;
    Control pressedControl = Control::none;
    juce::String dragError;
};

// A short vertical list of rows that scrolls with the mouse wheel when it has
// more entries than fit. Rows are kept per entry id, so an updating status
// (e.g. Converting -> Converted) changes the SAME row instead of replacing it.
class FileListView final : public juce::Component
{
public:
    static constexpr int rowHeight = 36;

    FileListView() = default;

    void setEntries (std::vector<FileEntry> newEntries);
    int getEntryCount() const noexcept { return static_cast<int> (entries.size()); }
    const std::vector<FileEntry>& getEntries() const noexcept { return entries; }
    int getContentHeight() const noexcept { return getEntryCount() * rowHeight; }
    int getScrollOffset() const noexcept { return scrollOffset; }
    FinishedFileRow* findRow (int entryId) const;
    bool isAnyRowDragging() const;

    void resized() override;
    void paintOverChildren (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    std::function<void (const FileEntry&)> onRemove;
    // A click on the list's empty background (not on a row).
    std::function<void()> onBackgroundClick;

private:
    void layoutRows();
    void setScrollOffset (int newOffset);

    std::vector<FileEntry> entries;
    std::vector<std::unique_ptr<FinishedFileRow>> rows;
    int scrollOffset = 0;
};

class MediaToolsView final : public juce::Component,
                             private juce::Timer
{
public:
    explicit MediaToolsView (juce::ValueTree persistentState, MediaJobService& jobs);
    ~MediaToolsView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void dismissUrlFocus();

private:
    struct Layout
    {
        juce::Rectangle<int> divider;
        juce::Rectangle<int> linkHeader, converterHeader;
        juce::Rectangle<int> urlField, importButton, progress, result, downloadList;
        juce::Rectangle<int> linkFooter, folderLink, actionLink, linkClear;
        juce::Rectangle<int> dropZone, converterMessage, queue, bitrate, convertShow, convertFolder, convertButton, clearLink;
    };

    Layout computeLayout();
    void timerCallback() override;
    void ensureTimer();
    void updateVisibility();
    void refreshLinkUi();
    void refreshConverterUi();
    void clearDownloadedFiles();
    void clearConversionQueue();
    void showMatchConfirmation (const ImportSnapshot& snapshot);

    void startImport();
    void addFiles (const juce::Array<juce::File>& files);
    void startOrCancelConversion();
    void chooseFolder (const juce::String& title, const juce::File& start,
                       std::function<void (const juce::File&)> onChosen);
    void browseForFiles();
    juce::String getSavedFolderPath (const juce::Identifier& name) const;
    void setImportFolder (const juce::File& folder);
    void setConverterFolder (const juce::File& folder);

    juce::ValueTree state;
    MediaJobService& jobs;
    Mp3Converter& converterEngine;
    LinkImporter& importer;
    juce::String confirmationPromptedFor;

    juce::File converterFolder;
    juce::File importFolder;
    int bitrateKbps = 192;
    bool importFolderMissing = false;
    bool converterFolderMissing = false;

    LinkTextEditor urlField;
    juce::TextButton importButton;
    TextLink actionLink;
    TextLink importFolderLink;
    ResultLabel resultLabel;
    FileListView downloadList;
    TextLink linkClearLink;
    juce::Image artworkImage;
    juce::String loadedArtworkUrl;

    DropZone dropZone;
    FileListView queueView;
    BitrateSelector bitrateSelector;
    TextLink converterShowLink;
    TextLink converterFolderLink;
    TextLink clearLink;
    juce::TextButton convertButton;

    std::unique_ptr<juce::FileChooser> chooser;

    double importProgress = 0.0;
    bool importShowsProgress = false;
    bool ffmpegAvailable = true;
    bool ffmpegChecked = false;
    juce::String converterNote;
    juce::String converterMessage;
    juce::String shownConverterNote;
    juce::Colour converterMessageColour { theme::mutedText };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MediaToolsView)
};
} // namespace nbridge
