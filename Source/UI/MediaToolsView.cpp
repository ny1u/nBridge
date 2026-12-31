#include "MediaToolsView.h"

#include "MediaTools/MediaJobService.h"

#include "UserSettings.h"

#include <algorithm>
#include <cmath>

namespace nbridge
{
namespace
{
// The asynchronous confirmation can outlive the editor.
class MatchWindow final : public juce::AlertWindow
{
public:
    explicit MatchWindow (const juce::String& message, juce::Component* owner)
        : AlertWindow ("Verify the Spotify match", message, juce::MessageBoxIconType::QuestionIcon, owner)
    {
        setLookAndFeel (&style);
    }

    ~MatchWindow() override { setLookAndFeel (nullptr); }

private:
    theme::NBridgeLookAndFeel style;
};

constexpr int sectionHeaderHeight = 24;
constexpr int sectionGap = 6;
constexpr int dividerHeight = 1;
constexpr int saveButtonWidth = 64;
constexpr int linkFieldHeight = 32;
constexpr int finishedFileHeight = 36;

juce::String arrowRight() { return juce::String::charToString ((juce::juce_wchar) 0x2192); }
juce::String dot()        { return juce::String::charToString ((juce::juce_wchar) 0x00B7); }
juce::String emDash()     { return juce::String::charToString ((juce::juce_wchar) 0x2014); }

juce::String shortSize (int64_t bytes)
{
    return juce::File::descriptionOfSizeInBytes (bytes);
}

juce::String formatSeconds (int seconds)
{
    if (seconds <= 0)
        return {};
    return juce::String (seconds / 60) + ":"
         + juce::String (seconds % 60).paddedLeft ('0', 2);
}

juce::String ellipsize (const juce::String& text, const juce::Font& font, int maxWidth)
{
    if (text.isEmpty() || maxWidth <= 0)
        return {};
    if (juce::GlyphArrangement::getStringWidthInt (font, text) <= maxWidth)
        return text;

    const auto ellipsis = juce::String::charToString ((juce::juce_wchar) 0x2026);
    auto shortened = text;
    while (shortened.isNotEmpty())
    {
        shortened = shortened.dropLastCharacters (1).trimEnd();
        if (juce::GlyphArrangement::getStringWidthInt (font, shortened + ellipsis) <= maxWidth)
            return shortened + ellipsis;
    }

    return ellipsis;
}
} // namespace

//==============================================================================
void TextLink::setText (const juce::String& newText, juce::Justification newJustification)
{
    text = newText;
    justification = newJustification;
    repaint();
}

void TextLink::setClickableTextOnly (bool shouldBeTextOnly)
{
    if (textOnlyClick == shouldBeTextOnly)
        return;

    textOnlyClick = shouldBeTextOnly;
    repaint();
}

juce::Rectangle<int> TextLink::getTextBounds() const
{
    const auto font = theme::font (13.8f);
    const auto width = juce::jmin (getWidth(),
                                   juce::GlyphArrangement::getStringWidthInt (font, text));
    auto area = getLocalBounds().withWidth (width);

    if (justification.testFlags (juce::Justification::right))
        area.setX (getWidth() - width);
    else if (justification.testFlags (juce::Justification::horizontallyCentred))
        area.setX ((getWidth() - width) / 2);

    return area;
}

bool TextLink::hitTest (int x, int y)
{
    return textOnlyClick ? getTextBounds().contains (x, y)
                         : juce::Component::hitTest (x, y);
}

void TextLink::paint (juce::Graphics& g)
{
    g.setColour ((hovering && isEnabled() ? theme::accentBright : theme::mutedText)
                     .withAlpha (isEnabled() ? 1.0f : 0.4f));
    g.setFont (theme::font (13.8f));
    g.drawText (text, getLocalBounds(), justification, true);
}

void TextLink::mouseDown (const juce::MouseEvent&)
{
    if (onClick != nullptr)
        onClick();
}

void TextLink::mouseEnter (const juce::MouseEvent&) { hovering = true; repaint(); }
void TextLink::mouseExit (const juce::MouseEvent&)  { hovering = false; repaint(); }

//==============================================================================
BitrateSelector::BitrateSelector()
{
    setTooltip ("MP3 bitrate");
}

void BitrateSelector::setValue (int kbps)
{
    if (std::find (std::begin (options), std::end (options), kbps) == std::end (options))
        kbps = 192;

    if (kbps == value)
        return;

    value = kbps;
    repaint();
}

void BitrateSelector::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);

    const auto inner = bounds.reduced (3.0f);
    const auto width = inner.getWidth() / 4.0f;

    for (int i = 0; i < 4; ++i)
    {
        const auto segment = juce::Rectangle<float> (inner.getX() + width * static_cast<float> (i),
                                                     inner.getY(), width, inner.getHeight());
        const auto selected = options[i] == value;

        if (selected)
        {
            g.setColour (theme::activeTab);
            g.fillRoundedRectangle (segment, 3.0f);
        }

        if (i == hoverIndex)
        {
            if (! selected)
            {
                g.setColour (theme::accent.withAlpha (0.12f));
                g.fillRoundedRectangle (segment, 3.0f);
            }
            g.setColour (theme::accent.withAlpha (selected ? 0.62f : 0.34f));
            g.drawRoundedRectangle (segment.reduced (0.5f), 3.0f, 1.0f);
        }

        g.setColour (i == hoverIndex ? juce::Colours::white
                                      : selected ? theme::accentBright : theme::text);
        g.setFont (theme::font (13.8f));
        g.drawText (juce::String (options[i]), segment, juce::Justification::centred, false);
    }
}

void BitrateSelector::mouseDown (const juce::MouseEvent& event)
{
    const auto index = juce::jlimit (0, 3, event.x * 4 / juce::jmax (1, getWidth()));
    if (options[index] == value)
        return;

    value = options[index];
    repaint();

    if (onChange != nullptr)
        onChange (value);
}

void BitrateSelector::mouseMove (const juce::MouseEvent& event)
{
    const auto index = juce::jlimit (0, 3, event.x * 4 / juce::jmax (1, getWidth()));
    if (index != hoverIndex)
    {
        hoverIndex = index;
        repaint();
    }
}

void BitrateSelector::mouseExit (const juce::MouseEvent&)
{
    hoverIndex = -1;
    repaint();
}

//==============================================================================
DropZone::DropZone()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Drop MP4 files here, or click to choose files");
}

void DropZone::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto active = dragging || hovering;

    g.setColour (dragging ? theme::accent.withAlpha (0.12f) : theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);

    juce::Path outline;
    outline.addRoundedRectangle (bounds, 3.0f);
    juce::Path dashed;
    const float dashes[] { 5.0f, 4.0f };
    juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
    g.setColour (active ? theme::accent : theme::stroke);
    g.fillPath (dashed);

    g.setColour (theme::faintText);
    g.setFont (theme::font (12.5f));
    g.drawText ("MP4, MOV, MKV, WEBM " + arrowRight() + " MP3",
                bounds, juce::Justification::centred, true);
}

void DropZone::mouseDown (const juce::MouseEvent&)
{
    if (onBrowse != nullptr)
        onBrowse();
}

void DropZone::mouseEnter (const juce::MouseEvent&) { hovering = true; repaint(); }
void DropZone::mouseExit (const juce::MouseEvent&)  { hovering = false; repaint(); }

bool DropZone::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& path : files)
        if (Mp3Converter::isSupportedInput (juce::File (path)) || juce::File (path).isDirectory())
            return true;

    return false;
}

void DropZone::fileDragEnter (const juce::StringArray&, int, int) { dragging = true; repaint(); }
void DropZone::fileDragExit (const juce::StringArray&)             { dragging = false; repaint(); }

void DropZone::filesDropped (const juce::StringArray& files, int, int)
{
    dragging = false;
    repaint();

    juce::Array<juce::File> result;
    for (const auto& path : files)
    {
        const juce::File file (path);
        if (file.isDirectory())
        {
            for (const auto& child : file.findChildFiles (juce::File::findFiles, false))
                result.add (child);
        }
        else
        {
            result.add (file);
        }
    }

    if (onFiles != nullptr)
        onFiles (result);
}

//==============================================================================
LinkTextEditor::LinkTextEditor()
{
    setMultiLine (false);
    setReturnKeyStartsNewLine (false);
    setJustification (juce::Justification::centredLeft);
    setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
}

void LinkTextEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);

    juce::TextEditor::paint (g);

    g.setColour (hasKeyboardFocus (true) ? theme::accent : theme::stroke);
    g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
}

void ResultLabel::mouseDown (const juce::MouseEvent&)
{
    if (diagnostic.isNotEmpty())
    {
        juce::SystemClipboard::copyTextToClipboard (diagnostic);
        setTooltip ("Error details copied");
    }
}

void ResultLabel::paint (juce::Graphics& g)
{
    const auto text = getText();
    if (text.isEmpty())
        return;

    g.setColour (findColour (juce::Label::textColourId)
                     .withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
    g.setFont (getFont());

    const auto area = getLocalBounds();
    const auto lineHeight = juce::jmax (1, juce::roundToInt (getFont().getHeight()));
    const auto maxLines = juce::jmax (1, area.getHeight() / lineHeight);
    const auto textJustification = getJustificationType();

    juce::StringArray lines;
    lines.addLines (text);

    auto lineArea = area.withHeight (lineHeight);
    for (int i = 0; i < juce::jmin (lines.size(), maxLines); ++i)
    {
        // Keep long paths readable instead of compressing the glyphs.
        g.drawText (lines[i], lineArea, textJustification, true);
        lineArea.translate (0, lineHeight);
    }
}

//==============================================================================
FinishedFileRow::FinishedFileRow()
{
    setInterceptsMouseClicks (true, false);
    refreshCursorAndTooltip();
}

bool FinishedFileRow::canStartDrag() const noexcept
{
    return entry.kind == FileEntry::Kind::finished && entry.file != juce::File() && fileExists;
}

void FinishedFileRow::setEntry (const FileEntry& newEntry)
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto fileChanged = newEntry.file != entry.file;
    const auto existenceStale = static_cast<int64_t> (now) - lastExistenceCheck > 1500;

    if (fileChanged || existenceStale)
    {
        // Disk is only touched when the file changes or about every 1.5 s, not
        // on every repaint or every 10 Hz refresh.
        const auto exists = newEntry.file != juce::File() && newEntry.file.existsAsFile();
        lastExistenceCheck = static_cast<int64_t> (now);
        if (exists != fileExists)
        {
            fileExists = exists;
            repaint();
        }
    }

    if (entry == newEntry)
        return;

    entry = newEntry;
    if (fileChanged)
        dragError.clear();
    hoveredControl = Control::none;
    pressedControl = Control::none;
    refreshCursorAndTooltip();
    repaint();
}

juce::String FinishedFileRow::getDisplayedName() const
{
    const auto name = entry.name.isNotEmpty() ? entry.name : entry.file.getFileName();
    return ellipsize (name, theme::font (13.8f), getWidth() - 56);
}

juce::Rectangle<int> FinishedFileRow::getRemoveBounds() const
{
    return { getWidth() - 24, (getHeight() - 18) / 2, 22, 18 };
}

FinishedFileRow::Control FinishedFileRow::controlAt (juce::Point<int> position) const
{
    if (canModify() && getRemoveBounds().contains (position))
        return Control::remove;
    return Control::none;
}

void FinishedFileRow::refreshCursorAndTooltip()
{
    const auto available = canStartDrag();
    setMouseCursor (hoveredControl != Control::none ? juce::MouseCursor::PointingHandCursor
                    : available ? juce::MouseCursor::DraggingHandCursor
                                : juce::MouseCursor::NormalCursor);

    if (entry.id == 0 && entry.file == juce::File())
    {
        setTooltip ({});
        return;
    }

    if (hoveredControl == Control::remove)
    {
        switch (entry.kind)
        {
            case FileEntry::Kind::waiting:    setTooltip ("Remove from the queue."); break;
            case FileEntry::Kind::converting: setTooltip ("Stop this conversion and remove it. Other files continue."); break;
            default:                          setTooltip ("Remove this entry. The audio file stays on disk."); break;
        }
        return;
    }

    if (entry.kind != FileEntry::Kind::finished)
    {
        setTooltip (entry.file.getFullPathName().isNotEmpty() ? entry.file.getFullPathName() : entry.name);
        return;
    }

    auto tip = entry.file.getFullPathName();
    if (available)
        tip += "\nDrag into the DAW Playlist. The source file is never moved."
               "\nIf the host blocks external dragging, use Show in folder.";
    else
        tip += "\nThis file no longer exists. Choose Show in folder to browse the save location.";
    setTooltip (tip);
}

void FinishedFileRow::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto finished = entry.kind == FileEntry::Kind::finished;
    const auto available = canStartDrag();

    // No resting card or divider: this is part of the existing section. The
    // rounded tint appears only as direct manipulation feedback.
    // Waiting rows highlight only when the row itself is hovered; the X there
    // stays a local hit target. Finished rows also highlight from the X.
    const auto rowHovered = hovering
                            && (hoveredControl == Control::none
                                || entry.kind != FileEntry::Kind::waiting);
    if (dragging || rowHovered)
    {
        g.setColour (dragging ? theme::accent.withAlpha (0.15f)
                              : theme::panel.withAlpha (0.72f));
        g.fillRoundedRectangle (bounds, 3.0f);
        if (dragging)
        {
            g.setColour (theme::accent.withAlpha (0.65f));
            g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
        }
    }

    const auto gripColour = dragging || (hovering && finished) ? theme::accentBright : theme::faintText;
    g.setColour (gripColour.withAlpha (available ? 1.0f : finished ? 0.55f : 0.3f));
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 2; ++column)
            g.fillEllipse (4.0f + static_cast<float> (column) * 4.0f,
                           12.0f + static_cast<float> (row) * 5.0f, 2.0f, 2.0f);

    const auto titleArea = getLocalBounds().withTrimmedLeft (17).withTrimmedRight (30);
    g.setColour (available || ! finished ? theme::text : theme::mutedText);
    g.setFont (theme::font (13.8f));
    g.drawText (getDisplayedName(), titleArea.withHeight (17).translated (0, 1),
                juce::Justification::centredLeft, false);

    const auto sizeText = shortSize (entry.sizeBytes > 0 ? entry.sizeBytes : entry.file.getSize());
    juce::String status;
    juce::Colour statusColour = theme::faintText;

    if (dragError.isNotEmpty())
    {
        status = dragError;
        statusColour = theme::red;
    }
    else
    {
        switch (entry.kind)
        {
            case FileEntry::Kind::waiting:
                status = "Waiting " + dot() + " " + sizeText;
                break;
            case FileEntry::Kind::converting:
                status = entry.detail + " " + juce::String (juce::roundToInt (entry.progress * 100.0)) + "%";
                statusColour = theme::accentBright;
                break;
            case FileEntry::Kind::failed:
                status = "Error " + dot() + " " + entry.detail;
                statusColour = theme::red;
                break;
            case FileEntry::Kind::cancelled:
                status = "Cancelled";
                break;
            case FileEntry::Kind::finished:
                if (! available)
                {
                    status = "File missing " + emDash() + " use Show in folder";
                    statusColour = theme::amber;
                }
                else if (dragging)
                {
                    status = "Dragging" + juce::String::charToString ((juce::juce_wchar) 0x2026)
                           + " drop in the DAW Playlist";
                    statusColour = theme::accentBright;
                }
                else if (hovering)
                {
                    status = "Drag to DAW Playlist " + dot() + " " + sizeText;
                    statusColour = theme::accentBright;
                }
                else
                {
                    status = entry.statusLabel + " " + dot() + " " + sizeText + " " + dot() + " drag to Playlist";
                    if (entry.statusLabel == "Converted")
                        statusColour = theme::green;
                }
                break;
        }
    }

    const auto statusArea = getLocalBounds().withTrimmedLeft (17).withTrimmedRight (4);
    g.setColour (statusColour);
    g.setFont (theme::font (11.5f));
    g.drawText (status, statusArea.withTrimmedTop (19).withHeight (13),
                juce::Justification::centredLeft, true);

    if (entry.kind == FileEntry::Kind::converting)
    {
        const juce::Rectangle<float> track (17.0f, static_cast<float> (getHeight() - 3),
                                            static_cast<float> (getWidth() - 21), 2.0f);
        g.setColour (theme::meterTrack);
        g.fillRoundedRectangle (track, 1.0f);
        g.setColour (theme::accent);
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * static_cast<float> (juce::jlimit (0.0, 1.0, entry.progress))), 1.0f);
    }

    // Individual remove (X): removes only this entry; the audio file stays.
    const auto removeArea = getRemoveBounds();
    if (hoveredControl == Control::remove || pressedControl == Control::remove)
    {
        g.setColour (theme::accent.withAlpha (pressedControl == Control::remove ? 0.22f : 0.13f));
        g.fillRoundedRectangle (removeArea.toFloat(), 3.0f);
    }

    const auto cross = removeArea.toFloat().reduced (6.0f, 4.0f);
    juce::Path crossPath;
    crossPath.startNewSubPath (cross.getX(), cross.getY());
    crossPath.lineTo (cross.getRight(), cross.getBottom());
    crossPath.startNewSubPath (cross.getRight(), cross.getY());
    crossPath.lineTo (cross.getX(), cross.getBottom());
    g.setColour ((isRemoveHovered() ? theme::accentBright : theme::faintText)
                    .withAlpha (canModify() ? 1.0f : 0.4f));
    g.strokePath (crossPath, juce::PathStrokeType (1.2f));
}

void FinishedFileRow::mouseEnter (const juce::MouseEvent&)
{
    hovering = true;
    refreshCursorAndTooltip();
    repaint();
}

void FinishedFileRow::mouseExit (const juce::MouseEvent&)
{
    hovering = false;
    hoveredControl = Control::none;
    refreshCursorAndTooltip();
    repaint();
}

void FinishedFileRow::mouseMove (const juce::MouseEvent& event)
{
    const auto control = controlAt (event.getPosition());
    if (hoveredControl != control)
    {
        hoveredControl = control;
        refreshCursorAndTooltip();
        repaint();
    }
}

void FinishedFileRow::mouseDown (const juce::MouseEvent& event)
{
    const auto control = controlAt (event.getPosition());
    if (control != Control::none && event.mods.isLeftButtonDown())
    {
        pressedControl = control;
        dragArmed = false;
        repaint();
        return;
    }

    // Only finished files can be dragged; queued/converting rows are inert.
    dragArmed = event.mods.isLeftButtonDown() && entry.kind == FileEntry::Kind::finished;
    dragError.clear();
    if (dragArmed && ! canStartDrag())
        dragError = "File is missing " + emDash() + " use Show in folder";
    repaint();
}

void FinishedFileRow::mouseDrag (const juce::MouseEvent& event)
{
    if (pressedControl != Control::none)
        return;

    if (! dragArmed || dragging || event.getDistanceFromDragStart() < 5)
        return;

    dragArmed = false;
    beginExternalDrag();
}

void FinishedFileRow::mouseUp (const juce::MouseEvent& event)
{
    dragArmed = false;
    const auto activated = pressedControl;
    pressedControl = Control::none;

    if (activated != Control::none)
    {
        if (activated == controlAt (event.getPosition()) && activated == Control::remove && onRemove != nullptr)
            onRemove();
        repaint();
    }
}

void FinishedFileRow::beginExternalDrag()
{
    if (! canStartDrag())
    {
        dragError = "File is missing " + emDash() + " use Show in folder";
        repaint();
        return;
    }

    juce::StringArray files;
    files.add (entry.file.getFullPathName());

    dragging = true;
    dragError.clear();
    repaint();

    juce::Component::SafePointer<FinishedFileRow> safeThis (this);
    const auto started = juce::DragAndDropContainer::performExternalDragDropOfFiles (
        files, false, this, [safeThis]
        {
            // JUCE's callback only means that the OLE drag ended. It does not
            // prove that the host accepted the file, so never show a fake
            // "imported" success here.
            if (auto* row = safeThis.getComponent())
            {
                row->dragging = false;
                row->repaint();
            }
        });

    if (! started)
    {
        dragging = false;
        dragError = "External drag unavailable " + emDash() + " use Show in folder";
        repaint();
    }
}

//==============================================================================
void FileListView::setEntries (std::vector<FileEntry> newEntries)
{
    const auto previousCount = getEntryCount();

    // Rows are matched by id so an entry keeps its row and its position while
    // its status changes (Waiting -> Converting -> Converted).
    std::vector<std::unique_ptr<FinishedFileRow>> newRows;
    newRows.reserve (newEntries.size());

    for (const auto& entry : newEntries)
    {
        std::unique_ptr<FinishedFileRow> row;
        for (auto& existing : rows)
        {
            if (existing != nullptr && existing->getEntry().id == entry.id)
            {
                row = std::move (existing);
                break;
            }
        }

        if (row == nullptr)
        {
            row = std::make_unique<FinishedFileRow>();
            row->onRemove = [safeThis = juce::Component::SafePointer<FileListView> (this), id = entry.id]
            {
                // Deferred: removing the entry destroys this very row, which
                // must not happen inside its own mouse handler.
                juce::MessageManager::callAsync ([safeThis, id]
                {
                    auto* list = safeThis.getComponent();
                    if (list == nullptr || list->onRemove == nullptr)
                        return;

                    for (const auto& current : list->entries)
                        if (current.id == id)
                        {
                            const auto entryCopy = current;
                            list->onRemove (entryCopy);
                            return;
                        }
                });
            };
            addAndMakeVisible (*row);
        }

        row->setEntry (entry);
        newRows.push_back (std::move (row));
    }

    // Rows whose entries disappeared are destroyed here (unmatched ones remain
    // in `rows` and are released when it is replaced below).
    rows = std::move (newRows);
    entries = std::move (newEntries);

    // A new entry scrolls into view; otherwise keep the position.
    if (getEntryCount() > previousCount)
        scrollOffset = juce::jmax (0, getContentHeight() - getHeight());

    setScrollOffset (scrollOffset);
    layoutRows();
    repaint();
}

FinishedFileRow* FileListView::findRow (int entryId) const
{
    for (const auto& row : rows)
        if (row != nullptr && row->getEntry().id == entryId)
            return row.get();

    return nullptr;
}

bool FileListView::isAnyRowDragging() const
{
    return std::any_of (rows.begin(), rows.end(), [] (const std::unique_ptr<FinishedFileRow>& row)
    {
        return row != nullptr && row->isDragging();
    });
}

void FileListView::setScrollOffset (int newOffset)
{
    const auto maxOffset = juce::jmax (0, getContentHeight() - getHeight());
    const auto clamped = juce::jlimit (0, maxOffset, newOffset);
    if (clamped == scrollOffset)
        return;

    scrollOffset = clamped;
    layoutRows();
    repaint();
}

void FileListView::layoutRows()
{
    int y = -scrollOffset;
    for (auto& row : rows)
    {
        row->setBounds (0, y, getWidth(), rowHeight);
        y += rowHeight;
    }
}

void FileListView::resized()
{
    setScrollOffset (scrollOffset);
    layoutRows();
}

void FileListView::mouseDown (const juce::MouseEvent&)
{
    // Rows handle their own clicks; this is the empty background around them.
    if (onBackgroundClick != nullptr)
        onBackgroundClick();
}

void FileListView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (getContentHeight() <= getHeight() || wheel.deltaY == 0.0f)
        return;

    setScrollOffset (scrollOffset + (wheel.deltaY > 0.0f ? -rowHeight : rowHeight));
}

void FileListView::paintOverChildren (juce::Graphics& g)
{
    const auto content = getContentHeight();
    if (content <= getHeight() || getHeight() <= 0)
        return;

    // Thin scroll indicator on the right edge (no track, no frame).
    const auto height = static_cast<float> (getHeight());
    const auto thumbHeight = juce::jmax (14.0f, height * height / static_cast<float> (content));
    const auto travel = height - thumbHeight;
    const auto position = travel * static_cast<float> (scrollOffset)
                        / static_cast<float> (juce::jmax (1, content - getHeight()));
    g.setColour (theme::accent);
    g.fillRoundedRectangle (static_cast<float> (getWidth()) - 4.0f, position, 4.0f, thumbHeight, 2.0f);
}

//==============================================================================
MediaToolsView::MediaToolsView (juce::ValueTree persistentState, MediaJobService& jobService)
    : state (std::move (persistentState)),
      jobs (jobService),
      converterEngine (jobService.mp3Converter()),
      importer (jobService.linkImporter())
{
    const auto musicFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    const auto downloadFolder = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                    .getChildFile ("Downloads");

    const auto importPath = getSavedFolderPath ("mediaImportDir");
    const auto outPath = getSavedFolderPath ("mediaOutDir");

    if (importPath.isNotEmpty() && juce::File (importPath).isDirectory())
        importFolder = juce::File (importPath);
    else
        importFolder = downloadFolder;

    if (outPath.isNotEmpty() && juce::File (outPath).isDirectory())
        converterFolder = juce::File (outPath);
    else
        converterFolder = musicFolder;

    // A saved folder that disappeared is not silently replaced: the next
    // import/convert asks for a new one, and every other setting is kept.
    // Test the saved path itself, not the fallback folder.
    importFolderMissing = importPath.isNotEmpty() && ! juce::File (importPath).isDirectory();
    converterFolderMissing = outPath.isNotEmpty() && ! juce::File (outPath).isDirectory();

    const auto savedBitrate = state.hasProperty ("mediaBitrate")
        ? static_cast<int> (state.getProperty ("mediaBitrate", 192))
        : user_settings::getInt ("mediaBitrate", 192);
    bitrateKbps = savedBitrate == 128 || savedBitrate == 192
               || savedBitrate == 256 || savedBitrate == 320
        ? savedBitrate : 192;

    addAndMakeVisible (urlField);
    addAndMakeVisible (importButton);
    addAndMakeVisible (actionLink);
    addAndMakeVisible (importFolderLink);
    addAndMakeVisible (resultLabel);
    addAndMakeVisible (downloadList);
    addAndMakeVisible (linkClearLink);
    addAndMakeVisible (dropZone);
    addAndMakeVisible (queueView);
    addAndMakeVisible (bitrateSelector);
    addAndMakeVisible (converterShowLink);
    addAndMakeVisible (converterFolderLink);
    addAndMakeVisible (clearLink);
    addAndMakeVisible (convertButton);

    urlField.setFont (theme::font (14.8f));
    urlField.setTextToShowWhenEmpty ("https://youtu.be/...", theme::faintText);
    urlField.setIndents (12, 0);
    urlField.setSelectAllWhenFocused (true);
    urlField.setColour (juce::TextEditor::textColourId, theme::text);
    urlField.setColour (juce::TextEditor::highlightColourId, theme::accent.withAlpha (0.35f));
    urlField.setColour (juce::CaretComponent::caretColourId, theme::accentBright);
    urlField.onTextChange = [this] { refreshLinkUi(); };
    urlField.onReturnKey = [this] { startImport(); };

    importButton.setButtonText ("Save");
    importButton.setColour (juce::TextButton::buttonColourId, theme::accent);
    importButton.setColour (juce::TextButton::textColourOffId, theme::text);
    importButton.onClick = [this] { startImport(); };

    resultLabel.setFont (theme::font (13.8f));
    resultLabel.setJustificationType (juce::Justification::topLeft);
    // Saved paths are long and have no break opportunity, so allow the line to
    // shrink instead of being cut off at the right edge.
    resultLabel.setMinimumHorizontalScale (0.55f);
    resultLabel.setBorderSize ({ 0, 0, 0, 0 });
    resultLabel.setInterceptsMouseClicks (false, false);

    actionLink.setText ("Show in folder", juce::Justification::centredRight);
    actionLink.onClick = [this]
    {
        if (importFolder.isDirectory())
            importFolder.revealToUser();
    };

    converterShowLink.setText ("Show in folder", juce::Justification::centredRight);
    converterShowLink.onClick = [this]
    {
        if (converterFolder.isDirectory())
            converterFolder.revealToUser();
    };

    importFolderLink.setTooltip (importFolder.getFullPathName());
    converterShowLink.setTooltip (converterFolder.getFullPathName());
    importFolderLink.setTooltip ("Folder for downloaded files");
    importFolderLink.setClickableTextOnly (true);
    importFolderLink.onClick = [this]
    {
        chooseFolder ("Save downloads to", importFolder, [this] (const juce::File& folder)
        {
            setImportFolder (folder);
        });
    };

    dropZone.onFiles = [this] (const juce::Array<juce::File>& files) { addFiles (files); };
    dropZone.onBrowse = [this] { browseForFiles(); };

    bitrateSelector.setValue (bitrateKbps);
    bitrateSelector.onChange = [this] (int value)
    {
        bitrateKbps = value;
        state.setProperty ("mediaBitrate", value, nullptr);
        user_settings::setInt ("mediaBitrate", value);
    };

    converterFolderLink.setTooltip ("Folder for converted MP3 files");
    converterFolderLink.setClickableTextOnly (true);
    converterFolderLink.onClick = [this]
    {
        chooseFolder ("Save MP3 files to", converterFolder, [this] (const juce::File& folder)
        {
            setConverterFolder (folder);
        });
    };

    // X on a row removes only that entry (the audio file stays on disk).
    queueView.onRemove = [this] (const FileEntry& entry)
    {
        jobs.removeQueueEntry (entry.id);
        converterNote = {};
        refreshConverterUi();
    };

    downloadList.onRemove = [this] (const FileEntry& entry)
    {
        jobs.removeDownloadedFile (entry.file);
        refreshLinkUi();
    };

    // Clicking the empty list background counts as clicking an empty part of
    // the plugin, so it drops the URL field's focus like the section itself.
    downloadList.onBackgroundClick = [this] { dismissUrlFocus(); };
    queueView.onBackgroundClick = [this] { dismissUrlFocus(); };

    // One Clear per section, fixed at the section's bottom right. It empties
    // that section's whole list and never touches files on disk or the other
    // section.
    linkClearLink.setText ("Clear", juce::Justification::centredRight);
    linkClearLink.setTooltip ("Clear this list. Downloaded files stay on disk.");
    linkClearLink.onClick = [this] { clearDownloadedFiles(); };

    clearLink.setText ("Clear", juce::Justification::centredRight);
    clearLink.setTooltip ("Clear the whole queue. Converted MP3 files stay on disk.");
    clearLink.onClick = [this] { clearConversionQueue(); };

    convertButton.setColour (juce::TextButton::buttonColourId, theme::accent);
    convertButton.setColour (juce::TextButton::textColourOffId, theme::text);
    convertButton.onClick = [this] { startOrCancelConversion(); };

    setComponentID ("nbridge.mediaTools");
    urlField.setComponentID ("nbridge.media.url");
    importButton.setComponentID ("nbridge.media.import");
    resultLabel.setComponentID ("nbridge.media.result");
    downloadList.setComponentID ("nbridge.media.downloadList");
    linkClearLink.setComponentID ("nbridge.media.linkClear");
    dropZone.setComponentID ("nbridge.media.dropZone");
    queueView.setComponentID ("nbridge.media.queue");
    clearLink.setComponentID ("nbridge.media.queueClear");
    convertButton.setComponentID ("nbridge.media.convert");
    actionLink.setComponentID ("nbridge.media.importShow");
    importFolderLink.setComponentID ("nbridge.media.importFolder");
    converterShowLink.setComponentID ("nbridge.media.converterShow");
    converterFolderLink.setComponentID ("nbridge.media.converterFolder");
    bitrateSelector.setComponentID ("nbridge.media.bitrate");
    queueView.setComponentID ("nbridge.media.queue");

    refreshLinkUi();
    refreshConverterUi();
    updateVisibility();

    // The download belongs to the processor service; an editor that opens
    // while it is running restores the progress/result and keeps refreshing.
    const auto snapshot = importer.snapshot();
    if (snapshot.state != ImportState::Idle && snapshot.openUrl.isNotEmpty())
        urlField.setText (snapshot.openUrl, juce::dontSendNotification);
    if (importer.isBusy() || snapshot.state == ImportState::NeedsConfirmation)
        ensureTimer();
}

MediaToolsView::~MediaToolsView()
{
    // Both jobs belong to the processor service. Closing, hiding or recreating
    // the editor never cancels a download or a conversion batch.
    stopTimer();
}

juce::String MediaToolsView::getSavedFolderPath (const juce::Identifier& name) const
{
    const auto own = state.getProperty (name, {}).toString();
    if (own.isNotEmpty())
        return own;

    return user_settings::getString (name.toString(), {});
}

void MediaToolsView::setImportFolder (const juce::File& folder)
{
    importFolder = folder;
    importFolderMissing = false;
    state.setProperty ("mediaImportDir", folder.getFullPathName(), nullptr);
    user_settings::setString ("mediaImportDir", folder.getFullPathName());
    refreshLinkUi();
}

void MediaToolsView::setConverterFolder (const juce::File& folder)
{
    converterFolder = folder;
    converterFolderMissing = false;
    state.setProperty ("mediaOutDir", folder.getFullPathName(), nullptr);
    user_settings::setString ("mediaOutDir", folder.getFullPathName());
    refreshConverterUi();
}

void MediaToolsView::visibilityChanged()
{
    // The tab only drives the UI refresh; the download itself lives in the
    // processor service and is never stopped when the tab or editor is hidden.
    const auto snapshot = importer.snapshot();
    if (isShowing() && (converterEngine.isBusy() || importer.isBusy()
                        || snapshot.state == ImportState::NeedsConfirmation))
        ensureTimer();
}

void MediaToolsView::ensureTimer()
{
    if (! isTimerRunning())
        startTimerHz (10);
}

void MediaToolsView::timerCallback()
{
    refreshLinkUi();
    refreshConverterUi();

    if (! converterEngine.isBusy() && ! importer.isBusy()
        && importer.snapshot().state != ImportState::NeedsConfirmation)
        stopTimer();
}

void MediaToolsView::showMatchConfirmation (const ImportSnapshot& snapshot)
{
    const auto candidates = importer.getPendingCandidates();
    if (candidates.empty())
        return;

    juce::StringArray items;
    for (const auto& candidate : candidates)
    {
        auto line = candidate.title;
        if (candidate.channel.isNotEmpty())
            line << "  " << dot() << "  " << candidate.channel;
        const auto duration = formatSeconds (candidate.durationSeconds);
        if (duration.isNotEmpty())
            line << "  " << dot() << "  " << duration;
        items.add (line);
    }

    juce::Component::SafePointer<MediaToolsView> safeThis (this);
    auto* window = new MatchWindow (snapshot.message, this);
    window->addComboBox ("candidate", items, "Download this version");
    auto* combo = window->getComboBoxComponent ("candidate");
    window->addButton ("Download selected", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Skip", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [safeThis, combo] (int choice)
        {
            const auto index = combo != nullptr ? juce::jmax (0, combo->getSelectedItemIndex()) : 0;
            if (auto* view = safeThis.getComponent())
            {
                if (choice == 1)
                    view->importer.confirmPendingMatch (index);
                else
                    view->importer.skipPendingMatch();

                view->ensureTimer();
                view->refreshLinkUi();
            }
        }), true);
}

MediaToolsView::Layout MediaToolsView::computeLayout()
{
    Layout l;
    const auto w = getWidth();
    const auto h = getHeight();

    // Both sections are always open and share the available height evenly.
    const auto dividerY = h / 2;
    l.divider = { 0, dividerY, w, dividerHeight };

    const juce::Rectangle<int> linkArea (0, 0, w, dividerY);
    const juce::Rectangle<int> converterArea (0, dividerY + dividerHeight, w,
                                              juce::jmax (0, h - dividerY - dividerHeight));

    // ---- Link Import (top half) -----------------------------------------
    // Order: URL field + Save, success message, file list, footer with the
    // section's Clear fixed at the bottom right.
    l.linkHeader = { 0, linkArea.getY(), w, sectionHeaderHeight };

    const auto fieldY = l.linkHeader.getBottom() + sectionGap;
    l.urlField = { 0, fieldY, juce::jmax (0, w - saveButtonWidth - sectionGap), linkFieldHeight };
    l.importButton = { w - saveButtonWidth, fieldY, saveButtonWidth, linkFieldHeight };
    l.progress = { 0, fieldY + linkFieldHeight + 5, w, 3 };

    constexpr int footerHeight = 20;
    constexpr int clearWidth = 46;
    constexpr int showWidth = 84;
    l.linkFooter = { 0, linkArea.getBottom() - footerHeight, w, footerHeight };
    l.linkClear = { w - clearWidth, l.linkFooter.getY(), clearWidth, footerHeight };
    l.actionLink = { l.linkClear.getX() - sectionGap - showWidth, l.linkFooter.getY(), showWidth, footerHeight };
    l.folderLink = { 0, l.linkFooter.getY(), juce::jmax (0, l.actionLink.getX() - sectionGap), footerHeight };

    const auto messageY = l.progress.getBottom() + 6;
    const auto listBottom = l.linkFooter.getY() - 4;
    const auto hasMessage = resultLabel.getText().isNotEmpty();
    // Reserve room for the result, saved path and optional artwork.
    const auto messageHeight = ! hasMessage ? 0 : 44;
    l.result = { 0, messageY, w, juce::jmin (messageHeight, juce::jmax (0, listBottom - messageY)) };

    const auto listY = l.result.getBottom() + (messageHeight > 0 ? 4 : 0);
    l.downloadList = { 0, listY, w, juce::jmax (0, listBottom - listY) };

    // ---- MP4 to MP3 (bottom half) ---------------------------------------
    // Order: drop zone, message, queue list (rows turn into finished MP3s),
    // bitrate, footer (Save to / Show in folder / Clear, like Link Import),
    // then the full-width Convert button.
    l.converterHeader = { 0, converterArea.getY(), w, sectionHeaderHeight };

    // At the minimum editor height the converter half is short. Compact its
    // chrome just enough to keep one complete 36 px queue row visible; the
    // default and larger sizes keep the regular spacing.
    const auto compactConverter = converterArea.getHeight() < 220;
    auto y = l.converterHeader.getBottom() + (compactConverter ? 2 : sectionGap);
    l.dropZone = { 0, y, w, compactConverter ? 32 : 48 };
    y = l.dropZone.getBottom() + (compactConverter ? 2 : 5);

    const auto messageRows = converterNote.isNotEmpty() ? 26 : (compactConverter ? 12 : 14);
    l.converterMessage = { 0, y, w, messageRows };
    y = l.converterMessage.getBottom() + (compactConverter ? 2 : 3);

    constexpr int convertHeight = 36;
    constexpr int queueFooterHeight = 20;
    constexpr int queueClearWidth = 46;
    constexpr int convertShowWidth = 84;
    const auto bitrateHeight = compactConverter ? 22 : 28;

    // Convert spans the whole section; the footer moves above it and mirrors
    // the Link Import row: folder on the left, Show in folder, Clear.
    l.convertButton = { 0, converterArea.getBottom() - convertHeight, w, convertHeight };
    const auto footerY = l.convertButton.getY()
                         - (compactConverter ? 2 : sectionGap) - queueFooterHeight;
    l.clearLink = { w - queueClearWidth, footerY, queueClearWidth, queueFooterHeight };
    l.convertShow = { l.clearLink.getX() - sectionGap - convertShowWidth, footerY,
                      convertShowWidth, queueFooterHeight };
    l.convertFolder = { 0, footerY, juce::jmax (0, l.convertShow.getX() - sectionGap),
                        queueFooterHeight };

    const auto bitrateY = footerY - (compactConverter ? 2 : sectionGap) - bitrateHeight;
    l.bitrate = { w - juce::jmin (160, w), bitrateY, juce::jmin (160, w), bitrateHeight };

    const auto queueBottom = bitrateY - (compactConverter ? 2 : 4);
    l.queue = { 0, y, w, juce::jmax (0, queueBottom - y) };

    return l;
}

void MediaToolsView::resized()
{
    const auto l = computeLayout();
    urlField.setBounds (l.urlField);
    importButton.setBounds (l.importButton);

    auto resultBounds = l.result;
    if (artworkImage.isValid() && resultBounds.getWidth() > 60)
        resultBounds.removeFromLeft (52);
    resultLabel.setBounds (resultBounds);
    downloadList.setBounds (l.downloadList);
    linkClearLink.setBounds (l.linkClear);

    actionLink.setBounds (l.actionLink);
    importFolderLink.setBounds (l.folderLink);
    dropZone.setBounds (l.dropZone);
    queueView.setBounds (l.queue);
    bitrateSelector.setBounds (l.bitrate);
    converterShowLink.setBounds (l.convertShow);
    converterFolderLink.setBounds (l.convertFolder);
    convertButton.setBounds (l.convertButton);
    clearLink.setBounds (l.clearLink);
    updateVisibility();
}

void MediaToolsView::mouseDown (const juce::MouseEvent&)
{
    dismissUrlFocus();
}

void MediaToolsView::dismissUrlFocus()
{
    if (urlField.hasKeyboardFocus (true))
    {
        urlField.giveAwayKeyboardFocus();
        urlField.repaint();
    }
}

void MediaToolsView::updateVisibility()
{
    // Both sections stay open and visible at all times.
    urlField.setVisible (true);
    importButton.setVisible (true);
    resultLabel.setVisible (true);
    downloadList.setVisible (true);
    linkClearLink.setVisible (true);
    importFolderLink.setVisible (true);
    actionLink.setVisible (true);

    dropZone.setVisible (true);
    queueView.setVisible (true);
    bitrateSelector.setVisible (true);
    converterShowLink.setVisible (true);
    converterFolderLink.setVisible (true);
    convertButton.setVisible (true);
    clearLink.setVisible (true);
}

void MediaToolsView::paint (juce::Graphics& g)
{
    const auto l = computeLayout();

    const auto drawHeader = [&] (juce::Rectangle<int> area, const juce::String& title,
                                 const juce::String& hint, bool drawRule)
    {
        if (drawRule)
        {
            g.setColour (theme::divider);
            g.fillRect (area.withHeight (1));
        }

        g.setColour (theme::text);
        g.setFont (theme::font (15.0f));
        g.drawText (title, area.withTrimmedRight (12), juce::Justification::centredLeft, false);

        g.setColour (theme::faintText);
        g.setFont (theme::font (12.5f));
        g.drawText (hint, area.withTrimmedLeft (12), juce::Justification::centredRight, true);
    };

    // MainView already paints the page divider above Link Import.
    drawHeader (l.linkHeader, "Link Import",
                "YouTube " + dot() + " SoundCloud " + dot() + " Spotify", false);
    g.setColour (theme::divider);
    g.fillRect (l.divider);
    drawHeader (l.converterHeader, "MP4 to MP3",
                "FFmpeg " + dot() + " 128" + juce::String::charToString ((juce::juce_wchar) 0x2013) + "320 kbps", true);

    if (importShowsProgress)
    {
        g.setColour (theme::meterTrack);
        g.fillRoundedRectangle (l.progress.toFloat(), 1.5f);

        if (importProgress >= 0.0)
        {
            g.setColour (theme::accent);
            g.fillRoundedRectangle (l.progress.toFloat().withWidth (
                                        static_cast<float> (l.progress.getWidth()) * static_cast<float> (importProgress)), 1.5f);
        }
        else
        {
            // Indeterminate: a short bar sliding along the track.
            const auto phase = static_cast<float> (std::fmod (juce::Time::getMillisecondCounterHiRes() / 900.0, 1.0));
            const auto barWidth = static_cast<float> (l.progress.getWidth()) * 0.25f;
            const auto x = (static_cast<float> (l.progress.getWidth()) - barWidth) * phase;
            g.setColour (theme::accent);
            g.fillRoundedRectangle (static_cast<float> (l.progress.getX()) + x,
                                    static_cast<float> (l.progress.getY()), barWidth,
                                    static_cast<float> (l.progress.getHeight()), 1.5f);
        }
    }

    if (artworkImage.isValid() && l.result.getHeight() >= 40)
    {
        const juce::Rectangle<float> cover (static_cast<float> (l.result.getX()),
                                            static_cast<float> (l.result.getY()), 44.0f, 44.0f);
        juce::Path clip;
        clip.addRoundedRectangle (cover, 3.0f);
        g.saveState();
        g.reduceClipRegion (clip);
        g.drawImage (artworkImage, cover, juce::RectanglePlacement::centred
                                         | juce::RectanglePlacement::fillDestination);
        g.restoreState();
    }

    const auto message = converterNote.isNotEmpty() ? converterNote : converterMessage;
    if (message.isNotEmpty())
    {
        g.setColour (converterNote.isNotEmpty() ? theme::amber : converterMessageColour);
        g.setFont (theme::font (12.5f));
        g.drawFittedText (message, l.converterMessage, juce::Justification::topLeft,
                          converterNote.isNotEmpty() ? 2 : 1);
    }
}

//==============================================================================
void MediaToolsView::refreshLinkUi()
{
    const auto info = LinkImporter::classify (urlField.getText());
    const auto snapshot = importer.snapshot();
    const auto busy = importer.isBusy();
    const auto pendingConfirmation = snapshot.state == ImportState::NeedsConfirmation;
    const auto previousResult = resultLabel.getText();
    const auto previousArtwork = loadedArtworkUrl;
    const auto previousDownloadCount = downloadList.getEntryCount();

    // Every successful download is appended to the list (they never replace
    // each other) and stays while another import runs or fails.
    {
        std::vector<FileEntry> entries;
        for (const auto& file : jobs.getDownloadedFiles())
        {
            FileEntry entry;
            entry.id = file.getFullPathName().hashCode();
            if (entry.id == 0)
                entry.id = 1;
            entry.kind = FileEntry::Kind::finished;
            entry.file = file;
            entry.name = file.getFileName();
            entry.statusLabel = "Saved";
            entries.push_back (std::move (entry));
        }

        downloadList.setEntries (std::move (entries));
        linkClearLink.setEnabled (downloadList.getEntryCount() > 0);
        linkClearLink.repaint();
    }

    importFolderLink.setText (importFolderMissing ? juce::String ("Folder unavailable ") + emDash() + " choose"
                                                   : juce::String ("Save to: ") + importFolder.getFileName(),
                              juce::Justification::centredRight);
    importFolderLink.setTooltip (importFolderMissing ? importFolder.getFullPathName() + " (missing)"
                                                     : importFolder.getFullPathName());
    actionLink.setText ("Show in folder", juce::Justification::centredRight);
    actionLink.setTooltip (importFolder.getFullPathName());
    actionLink.setVisible (true);

    if (snapshot.artworkUrl != loadedArtworkUrl)
    {
        loadedArtworkUrl = snapshot.artworkUrl;
        artworkImage = snapshot.artwork.getSize() > 0
            ? juce::ImageFileFormat::loadFrom (snapshot.artwork.getData(), snapshot.artwork.getSize())
            : juce::Image();
    }

    importButton.setButtonText (busy || pendingConfirmation ? "Cancel" : "Save");
    importButton.setEnabled (busy || pendingConfirmation || info.platform != LinkPlatform::Unknown);
    importButton.setColour (juce::TextButton::buttonColourId,
                            busy || pendingConfirmation ? theme::panel : theme::accent);

    importShowsProgress = snapshot.state == ImportState::Working;
    importProgress = snapshot.progress;

    juce::String heading = snapshot.title;
    if (snapshot.author.isNotEmpty())
        heading += (heading.isEmpty() ? juce::String() : " " + dot() + " ") + snapshot.author;
    if (snapshot.durationSeconds > 0)
    {
        const auto seconds = snapshot.durationSeconds % 60;
        heading += " " + dot() + " " + juce::String (snapshot.durationSeconds / 60)
                + ":" + juce::String (seconds).paddedLeft ('0', 2);
    }
    if (snapshot.trackCount > 1)
        heading += " " + dot() + " " + juce::String (snapshot.trackCount) + " tracks";

    juce::String text;
    juce::Colour colour = theme::mutedText;
    switch (snapshot.state)
    {
        case ImportState::Idle:
            break;
        case ImportState::Working:
            text = heading.isEmpty() ? snapshot.message : heading + "\n" + snapshot.message;
            break;
        case ImportState::Info:
        case ImportState::Downloaded:
            text = heading.isEmpty() ? snapshot.message : heading + "\n" + snapshot.message;
            colour = snapshot.state == ImportState::Downloaded ? theme::green : theme::text;
            break;
        case ImportState::Failed:
            text = "Click to copy: " + snapshot.message.upToFirstOccurrenceOf ("\n", false, false);
            colour = theme::red;
            break;
        case ImportState::NeedsConfirmation:
            text = heading.isEmpty() ? snapshot.message : heading + "\n" + snapshot.message;
            colour = theme::amber;
            break;
        case ImportState::Cancelled:
            text = "Cancelled";
            break;
    }

    const bool failed = snapshot.state == ImportState::Failed;
    resultLabel.setInterceptsMouseClicks (failed, false);
    resultLabel.setMouseCursor (failed ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    const auto detail = failed ? "nBridge | Link Import | " + LinkImporter::classify (snapshot.openUrl).platformName
                                     + "\n" + snapshot.message : juce::String();
    if (resultLabel.diagnostic != detail)
    {
        resultLabel.diagnostic = detail;
        resultLabel.setTooltip (failed ? snapshot.message + "\nClick to copy details" : juce::String());
    }
    resultLabel.setColour (juce::Label::textColourId, colour);
    resultLabel.setText (text, juce::dontSendNotification);

    if (pendingConfirmation && isShowing()
        && confirmationPromptedFor != snapshot.message)
    {
        confirmationPromptedFor = snapshot.message;
        showMatchConfirmation (snapshot);
    }

    if (previousResult != resultLabel.getText() || previousArtwork != loadedArtworkUrl
        || previousDownloadCount != downloadList.getEntryCount())
        resized();

    repaint();
}

void MediaToolsView::refreshConverterUi()
{
    const auto conversionJobs = converterEngine.snapshot();
    const auto busy = converterEngine.isBusy();

    int queued = 0, running = 0, done = 0, failed = 0;
    juce::File lastOutput;
    std::vector<FileEntry> entries;
    entries.reserve (conversionJobs.size());

    for (const auto& job : conversionJobs)
    {
        FileEntry entry;
        entry.id = job.id;
        entry.progress = job.progress;

        switch (job.status)
        {
            case JobStatus::Queued:
                ++queued;
                entry.kind = FileEntry::Kind::waiting;
                break;
            case JobStatus::Running:
                ++running;
                entry.kind = FileEntry::Kind::converting;
                entry.detail = job.message.isNotEmpty() ? job.message : juce::String ("Converting");
                break;
            case JobStatus::Done:
                ++done;
                lastOutput = job.output;
                entry.kind = FileEntry::Kind::finished;
                break;
            case JobStatus::Failed:
                ++failed;
                entry.kind = FileEntry::Kind::failed;
                entry.detail = job.message;
                break;
            case JobStatus::Cancelled:
                entry.kind = FileEntry::Kind::cancelled;
                break;
        }

        if (entry.kind == FileEntry::Kind::finished)
        {
            // The same entry now stands for the finished MP3: its name and
            // file change, its position in the queue does not.
            entry.file = job.output;
            entry.name = job.output.getFileName();
            entry.statusLabel = "Converted";
            entry.sizeBytes = job.sizeBytes;
        }
        else
        {
            entry.name = job.input.getFileName();
            entry.sizeBytes = job.sizeBytes;
        }

        entries.push_back (std::move (entry));
    }

    const auto total = static_cast<int> (conversionJobs.size());
    queueView.setEntries (std::move (entries));
    clearLink.setEnabled (total > 0);
    clearLink.repaint();

    // Message directly under the drop zone (the list follows below it).
    converterMessage = {};
    converterMessageColour = theme::mutedText;
    if (busy || running > 0)
    {
        converterMessage = "Converting " + juce::String (juce::jmin (total, done + failed + 1))
                         + " of " + juce::String (total);
    }
    else if (done > 0)
    {
        const auto folderName = lastOutput.getParentDirectory().getFileName();
        converterMessage = "Saved " + juce::String (done) + (done == 1 ? " MP3 file" : " MP3 files")
                         + (folderName.isNotEmpty() ? " to " + folderName : juce::String())
                         + (failed > 0 ? " " + dot() + " " + juce::String (failed) + " failed" : juce::String());
        converterMessageColour = theme::green;
    }
    else if (failed > 0)
    {
        converterMessage = juce::String (failed) + (failed == 1 ? " file" : " files") + " could not be converted";
        converterMessageColour = theme::red;
    }

    converterFolderLink.setText (converterFolderMissing
                                     ? juce::String ("Folder unavailable ") + emDash() + " choose"
                                     : juce::String ("Save to: ") + converterFolder.getFileName(),
                                 juce::Justification::centredRight);
    converterFolderLink.setTooltip (converterFolderMissing
                                        ? converterFolder.getFullPathName() + " (missing)"
                                        : converterFolder.getFullPathName());
    converterShowLink.setTooltip (converterFolder.getFullPathName());

    if (busy)
        convertButton.setButtonText ("Cancel");
    else
        convertButton.setButtonText (queued > 1 ? "Convert " + juce::String (queued) + " files" : "Convert to MP3");

    convertButton.setEnabled (busy || queued > 0);
    convertButton.setColour (juce::TextButton::buttonColourId, busy ? theme::panel : theme::accent);

    if (ffmpegChecked && ! ffmpegAvailable)
        converterNote = "FFmpeg was not found. Put ffmpeg.exe next to nBridge.vst3 or add it to PATH.";

    // The message row grows when a (two-line) note appears; the list below it
    // moves accordingly.
    if (shownConverterNote != converterNote)
    {
        shownConverterNote = converterNote;
        resized();
    }

    repaint();
}

void MediaToolsView::clearDownloadedFiles()
{
    if (downloadList.isAnyRowDragging())
        return;

    // Only this section's visible list: files on disk and the converter queue
    // are untouched.
    jobs.clearDownloadedFiles();
    refreshLinkUi();
}

void MediaToolsView::clearConversionQueue()
{
    if (queueView.isAnyRowDragging())
        return;

    // Empties the whole queue (waiting, converting and converted entries). A
    // running conversion is stopped; MP3 files on disk are never deleted.
    converterNote = {};
    jobs.clearQueue();
    refreshConverterUi();
}

//==============================================================================
void MediaToolsView::startImport()
{
    if (importer.isBusy())
    {
        importer.cancel();
        ensureTimer();
        return;
    }

    if (importer.hasPendingConfirmation())
    {
        importer.skipPendingMatch();
        ensureTimer();
        refreshLinkUi();
        return;
    }

    if (urlField.getText().trim().isEmpty())
    {
        resultLabel.setColour (juce::Label::textColourId, theme::amber);
        resultLabel.setText ("Paste a YouTube, SoundCloud, Spotify or direct file link first.",
                             juce::dontSendNotification);
        resized();
        return;
    }

    // Ask for a destination the first time instead of silently using Downloads.
    // A folder saved earlier that no longer exists is treated the same way,
    // without touching the bitrate or the other section's folder.
    if ((! state.hasProperty ("mediaImportDir") && ! user_settings::hasValue ("mediaImportDir"))
        || importFolderMissing || ! importFolder.isDirectory())
    {
        const auto start = importFolder.isDirectory() ? importFolder
                         : importFolder.getParentDirectory().isDirectory()
                             ? importFolder.getParentDirectory()
                             : juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        chooseFolder ("Choose a folder for downloaded audio", start, [this] (const juce::File& folder)
        {
            setImportFolder (folder);
            startImport();
        });
        return;
    }

    importer.reset();
    const auto error = importer.begin (urlField.getText(), importFolder);
    if (error.isNotEmpty())
    {
        resultLabel.setColour (juce::Label::textColourId, theme::red);
        resultLabel.setText (error, juce::dontSendNotification);
        resized();
        return;
    }

    ensureTimer();
    refreshLinkUi();
}

void MediaToolsView::addFiles (const juce::Array<juce::File>& files)
{
    const auto added = converterEngine.addFiles (files);
    converterNote = {};

    if (added == 0)
        converterNote = "No new video files were added. Supported: MP4, M4V, MOV, MKV, WEBM, AVI.";

    refreshConverterUi();
    resized();
}

void MediaToolsView::startOrCancelConversion()
{
    if (converterEngine.isBusy())
    {
        converterEngine.cancel();
        ensureTimer();
        return;
    }

    if (converterFolderMissing || ! converterFolder.isDirectory())
    {
        const auto start = converterFolder.getParentDirectory().isDirectory()
            ? converterFolder.getParentDirectory()
            : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        chooseFolder ("Choose a folder for converted MP3 files", start,
                      [this] (const juce::File& folder)
                      {
                          setConverterFolder (folder);
                          startOrCancelConversion();
                      });
        return;
    }

    ffmpegChecked = true;
    ffmpegAvailable = Mp3Converter::findFfmpeg().existsAsFile();

    converterNote = {};
    const auto error = converterEngine.start (converterFolder, bitrateKbps);
    if (error.isNotEmpty())
        converterNote = error;
    else
        ensureTimer();

    refreshConverterUi();
    resized();
}

void MediaToolsView::chooseFolder (const juce::String& title, const juce::File& start,
                                   std::function<void (const juce::File&)> onChosen)
{
    chooser = std::make_unique<juce::FileChooser> (title, start);
    juce::Component::SafePointer<MediaToolsView> safeThis (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safeThis, onChosen = std::move (onChosen)] (const juce::FileChooser& fc)
                          {
                              if (safeThis.getComponent() == nullptr)
                                  return;

                              const auto result = fc.getResult();
                              if (result.isDirectory() && onChosen != nullptr)
                                  onChosen (result);
                          });
}

void MediaToolsView::browseForFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose video files", converterFolder,
                                                   "*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi");
    juce::Component::SafePointer<MediaToolsView> safeThis (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safeThis] (const juce::FileChooser& fc)
                          {
                              if (safeThis.getComponent() == nullptr)
                                  return;

                              const auto results = fc.getResults();
                              if (! results.isEmpty())
                                  safeThis->addFiles (results);
                          });
}
} // namespace nbridge
