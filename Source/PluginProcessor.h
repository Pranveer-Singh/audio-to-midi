#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "PitchTracker.h"

// Passes audio through untouched. The work happens off the audio thread: load an audio file,
// track its melody, then save or drag the result out as a MIDI file.
class AudioToMidiProcessor : public juce::AudioProcessor
{
public:
    AudioToMidiProcessor();
    ~AudioToMidiProcessor() override;

    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Audio To MIDI"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- used by the editor (message thread) ----
    void analyseFile (const juce::File& file);
    void reanalyse() { const auto f = getSourceFile(); if (f.existsAsFile()) analyseFile (f); }
    bool isBusy() const { return busy.load(); }
    float getProgress() const { return progress.load(); }
    juce::String getStatus() const;
    std::vector<a2m::Note> getNotes() const;
    double getSourceLengthSeconds() const { return sourceLength.load(); }
    juce::File getSourceFile() const { const juce::ScopedLock sl (lock); return sourceFile; }

    // Writes the notes to a type-1 MIDI file at the host tempo (120 BPM if the host gives none).
    bool writeMidiFile (const juce::File& dest) const;
    juce::File writeTempMidiFile() const;

    juce::AudioProcessorValueTreeState apvts;

private:
    juce::AudioFormatManager formats;
    juce::ThreadPool pool { 1 };
    std::atomic<bool> busy { false }, cancel { false };
    std::atomic<float> progress { 0.0f };
    std::atomic<double> hostBpm { 120.0 }, sourceLength { 0.0 };

    mutable juce::CriticalSection lock;
    std::vector<a2m::Note> notes;
    juce::String status { "Load an audio file to start" };
    juce::File sourceFile;

    a2m::Settings currentSettings() const;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioToMidiProcessor)
};
