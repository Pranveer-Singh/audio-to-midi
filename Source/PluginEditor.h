#pragma once
#include "PluginProcessor.h"

// Draws the found notes as a simple piano roll.
class NoteView : public juce::Component
{
public:
    void setNotes (std::vector<a2m::Note> n, double lengthSec);
    void paint (juce::Graphics&) override;

private:
    std::vector<a2m::Note> notes;
    double length = 1.0;
};

// The strip you drag from to drop the MIDI file into FL Studio (or any DAW or folder).
class DragStrip : public juce::Component
{
public:
    explicit DragStrip (AudioToMidiProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

private:
    AudioToMidiProcessor& proc;
    bool dragging = false;
};

class AudioToMidiEditor : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          private juce::Timer
{
public:
    explicit AudioToMidiEditor (AudioToMidiProcessor&);
    ~AudioToMidiEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    void timerCallback() override;
    void chooseFile();
    void saveMidi();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<SliderAttachment> attachment;
    };

    AudioToMidiProcessor& proc;
    juce::TextButton loadButton { "Load audio..." }, reanalyseButton { "Analyse again" }, saveButton { "Save MIDI..." };
    juce::Label statusLabel;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };
    NoteView noteView;
    DragStrip dragStrip { proc };
    std::array<Knob, 5> knobs;
    std::unique_ptr<juce::FileChooser> chooser;
    size_t shownNoteCount = (size_t) -1;
    bool wasBusy = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioToMidiEditor)
};
