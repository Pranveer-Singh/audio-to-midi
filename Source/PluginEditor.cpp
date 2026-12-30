#include "PluginEditor.h"

namespace
{
const juce::Colour bg       { 0xff1c1d22 };
const juce::Colour panel    { 0xff26282f };
const juce::Colour accent   { 0xffffb347 };
const juce::Colour textDim  { 0xffa0a4ad };

bool isAudioFile (const juce::String& path)
{
    return juce::File (path).hasFileExtension ("mp3;wav;aif;aiff;flac;ogg");
}
}

// ---------------------------------------------------------------------------------------------
void NoteView::setNotes (std::vector<a2m::Note> n, double lengthSec)
{
    notes = std::move (n);
    length = juce::jmax (1.0, lengthSec);
    repaint();
}

void NoteView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (r, 6.0f);

    if (notes.empty())
    {
        g.setColour (textDim);
        g.drawText ("Drop an MP3, WAV or FLAC here, or press Load audio", r, juce::Justification::centred);
        return;
    }

    int lo = 127, hi = 0;
    double end = 0.0;
    for (const auto& n : notes)
    {
        lo = juce::jmin (lo, n.midiNote);
        hi = juce::jmax (hi, n.midiNote);
        end = juce::jmax (end, n.startSec + n.lengthSec);
    }
    lo -= 2; hi += 2;
    const double span = juce::jmax (length, end);
    const float rowH = r.getHeight() / (float) (hi - lo + 1);

    // Shade the black-key rows, like a piano roll
    for (int p = lo; p <= hi; ++p)
    {
        const int pc = ((p % 12) + 12) % 12;
        if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10)
        {
            g.setColour (juce::Colours::black.withAlpha (0.18f));
            g.fillRect (r.getX(), r.getBottom() - (p - lo + 1) * rowH, r.getWidth(), rowH);
        }
        if (pc == 0)
        {
            g.setColour (textDim.withAlpha (0.6f));
            g.setFont (10.0f);
            g.drawText (juce::MidiMessage::getMidiNoteName (p, true, true, 4),
                        juce::Rectangle<float> (r.getX() + 3, r.getBottom() - (p - lo + 1) * rowH - 6, 40, 12),
                        juce::Justification::left);
        }
    }

    for (const auto& n : notes)
    {
        const float x = r.getX() + (float) (n.startSec / span) * r.getWidth();
        const float w = juce::jmax (2.0f, (float) (n.lengthSec / span) * r.getWidth());
        const float y = r.getBottom() - (n.midiNote - lo + 1) * rowH;
        g.setColour (accent.withAlpha (0.35f + 0.65f * (float) n.velocity / 127.0f));
        g.fillRoundedRectangle (x, y + 1, w, juce::jmax (2.0f, rowH - 2), 2.0f);
    }
}

// ---------------------------------------------------------------------------------------------
void DragStrip::paint (juce::Graphics& g)
{
    const bool ready = ! proc.getNotes().empty() && ! proc.isBusy();
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (ready ? accent.withAlpha (0.2f) : panel);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (ready ? accent : textDim.withAlpha (0.4f));
    g.drawRoundedRectangle (r, 6.0f, 1.5f);
    g.drawText (ready ? "Drag the MIDI from here into FL Studio" : "MIDI appears here once notes are found",
                r, juce::Justification::centred);
}

void DragStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 6 || proc.isBusy() || proc.getNotes().empty())
        return;

    const auto f = proc.writeTempMidiFile();
    if (f.existsAsFile())
    {
        dragging = true;
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this,
                                                                   [this] { dragging = false; });
    }
}

// ---------------------------------------------------------------------------------------------
AudioToMidiEditor::AudioToMidiEditor (AudioToMidiProcessor& p)
    : AudioProcessorEditor (p), proc (p)
{
    const char* ids[]    = { "low", "high", "gate", "minlen", "strict" };
    const char* labels[] = { "Lowest note", "Highest note", "Gate", "Shortest note", "Strictness" };
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& k = knobs[i];
        k.slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
        k.label.setText (labels[i], juce::dontSendNotification);
        k.label.setJustificationType (juce::Justification::centred);
        k.label.setColour (juce::Label::textColourId, textDim);
        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.label);
        k.attachment = std::make_unique<SliderAttachment> (proc.apvts, ids[i], k.slider);
    }

    loadButton.onClick = [this] { chooseFile(); };
    reanalyseButton.onClick = [this] { proc.reanalyse(); };
    saveButton.onClick = [this] { saveMidi(); };
    for (auto* b : { &loadButton, &reanalyseButton, &saveButton })
        addAndMakeVisible (*b);

    statusLabel.setColour (juce::Label::textColourId, textDim);
    addAndMakeVisible (statusLabel);
    addChildComponent (progressBar);
    addAndMakeVisible (noteView);
    addAndMakeVisible (dragStrip);

    setResizable (true, true);
    setResizeLimits (560, 420, 1600, 1000);
    setSize (720, 480);
    timerCallback();
    startTimerHz (15);
}

AudioToMidiEditor::~AudioToMidiEditor() { stopTimer(); }

void AudioToMidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText ("Audio To MIDI", 16, 10, 300, 28, juce::Justification::left);
}

void AudioToMidiEditor::resized()
{
    auto r = getLocalBounds().reduced (16);
    r.removeFromTop (34);

    auto buttons = r.removeFromTop (30);
    loadButton.setBounds (buttons.removeFromLeft (120));
    buttons.removeFromLeft (8);
    reanalyseButton.setBounds (buttons.removeFromLeft (120));
    buttons.removeFromLeft (8);
    saveButton.setBounds (buttons.removeFromLeft (120));
    buttons.removeFromLeft (12);
    progressBar.setBounds (buttons);
    statusLabel.setBounds (buttons);

    r.removeFromTop (10);
    auto knobRow = r.removeFromBottom (110);
    const int w = knobRow.getWidth() / (int) knobs.size();
    for (auto& k : knobs)
    {
        auto cell = knobRow.removeFromLeft (w);
        k.label.setBounds (cell.removeFromTop (18));
        k.slider.setBounds (cell);
    }

    r.removeFromBottom (10);
    dragStrip.setBounds (r.removeFromBottom (40));
    r.removeFromBottom (10);
    noteView.setBounds (r);
}

void AudioToMidiEditor::timerCallback()
{
    const bool busy = proc.isBusy();
    progressValue = proc.getProgress();
    progressBar.setVisible (busy);
    statusLabel.setVisible (! busy);
    statusLabel.setText (proc.getStatus(), juce::dontSendNotification);
    reanalyseButton.setEnabled (! busy && proc.getSourceFile().existsAsFile());
    loadButton.setEnabled (! busy);

    auto notes = proc.getNotes();
    saveButton.setEnabled (! busy && ! notes.empty());
    if (notes.size() != shownNoteCount || wasBusy != busy)
    {
        shownNoteCount = notes.size();
        noteView.setNotes (std::move (notes), proc.getSourceLengthSeconds());
        dragStrip.repaint();
    }
    wasBusy = busy;
}

void AudioToMidiEditor::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose an audio file", juce::File(), "*.mp3;*.wav;*.aif;*.aiff;*.flac;*.ogg");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  proc.analyseFile (f);
                          });
}

void AudioToMidiEditor::saveMidi()
{
    const auto src = proc.getSourceFile();
    const auto start = src.getParentDirectory().getChildFile (src.getFileNameWithoutExtension() + ".mid");
    chooser = std::make_unique<juce::FileChooser> ("Save MIDI file", start, "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();
                              if (f == juce::File())
                                  return;
                              if (! f.hasFileExtension ("mid"))
                                  f = f.withFileExtension ("mid");
                              if (! proc.writeMidiFile (f))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                          "Audio To MIDI", "Could not save " + f.getFullPathName());
                          });
}

bool AudioToMidiEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && isAudioFile (files[0]);
}

void AudioToMidiEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (! files.isEmpty() && isAudioFile (files[0]) && ! proc.isBusy())
        proc.analyseFile (juce::File (files[0]));
}
