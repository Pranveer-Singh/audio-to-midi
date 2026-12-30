#include "PluginProcessor.h"
#include "PluginEditor.h"

using APF = juce::AudioParameterFloat;
using API = juce::AudioParameterInt;

juce::AudioProcessorValueTreeState::ParameterLayout AudioToMidiProcessor::createLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    auto noteName = [] (int v, int) { return juce::MidiMessage::getMidiNoteName (v, true, true, 4); };
    p.push_back (std::make_unique<API> (juce::ParameterID { "low", 1 },  "Lowest note",  12, 108, 36, juce::AudioParameterIntAttributes().withStringFromValueFunction (noteName)));
    p.push_back (std::make_unique<API> (juce::ParameterID { "high", 1 }, "Highest note", 12, 108, 84, juce::AudioParameterIntAttributes().withStringFromValueFunction (noteName)));
    p.push_back (std::make_unique<APF> (juce::ParameterID { "gate", 1 }, "Gate", juce::NormalisableRange<float> (-80.0f, -10.0f, 0.5f), -45.0f,
                                        juce::AudioParameterFloatAttributes().withLabel ("dB")));
    p.push_back (std::make_unique<APF> (juce::ParameterID { "minlen", 1 }, "Shortest note", juce::NormalisableRange<float> (20.0f, 500.0f, 1.0f), 60.0f,
                                        juce::AudioParameterFloatAttributes().withLabel ("ms")));
    p.push_back (std::make_unique<APF> (juce::ParameterID { "strict", 1 }, "Pitch strictness", juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.5f));
    return { p.begin(), p.end() };
}

AudioToMidiProcessor::AudioToMidiProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    formats.registerBasicFormats();   // WAV, AIFF, FLAC, Ogg, and MP3 (JUCE_USE_MP3AUDIOFORMAT)
}

AudioToMidiProcessor::~AudioToMidiProcessor()
{
    cancel = true;
    pool.removeAllJobs (true, 10000);
}

bool AudioToMidiProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono())
        && l.getMainInputChannelSet() == out;
}

void AudioToMidiProcessor::processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&)
{
    // Audio passes straight through. Only remember the tempo for MIDI export.
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto bpm = pos->getBpm())
                if (*bpm > 0.0) hostBpm = *bpm;
}

a2m::Settings AudioToMidiProcessor::currentSettings() const
{
    a2m::Settings s;
    s.lowestNote  = (int) *apvts.getRawParameterValue ("low");
    s.highestNote = (int) *apvts.getRawParameterValue ("high");
    if (s.highestNote < s.lowestNote) std::swap (s.lowestNote, s.highestNote);
    s.gateDb      = *apvts.getRawParameterValue ("gate");
    s.minNoteMs   = *apvts.getRawParameterValue ("minlen");
    // Strictness 0..1 maps to a YIN threshold of 0.30 (loose) .. 0.05 (strict)
    s.yinThreshold = 0.30f - 0.25f * apvts.getRawParameterValue ("strict")->load();
    return s;
}

void AudioToMidiProcessor::analyseFile (const juce::File& file)
{
    if (busy.exchange (true))
        return;

    cancel = false;
    progress = 0.0f;
    {
        const juce::ScopedLock sl (lock);
        sourceFile = file;
        status = "Reading " + file.getFileName() + "...";
    }

    const auto settings = currentSettings();
    pool.addJob ([this, file, settings]
    {
        auto setStatus = [this] (const juce::String& s) { const juce::ScopedLock sl (lock); status = s; };

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            setStatus ("Could not read " + file.getFileName());
            busy = false;
            return;
        }

        const double sr = reader->sampleRate;
        const auto length = reader->lengthInSamples;
        if (length > (juce::int64) (sr * 60.0 * 20.0))
        {
            setStatus ("That file is over 20 minutes long. Try a shorter clip.");
            busy = false;
            return;
        }

        const int numCh = (int) juce::jmin (2u, reader->numChannels);
        juce::AudioBuffer<float> audio (numCh, (int) length);
        reader->read (&audio, 0, (int) length, 0, true, numCh > 1);
        sourceLength = (double) length / sr;
        setStatus ("Finding notes...");

        a2m::PitchTracker tracker;
        auto found = tracker.analyse (audio.getArrayOfReadPointers(), numCh, length, sr, settings,
                                      [this] (float p) { progress = p; },
                                      [this] { return ! cancel.load(); });
        {
            const juce::ScopedLock sl (lock);
            if (! cancel.load())
            {
                notes = std::move (found);
                status = juce::String ((int) notes.size()) + " notes found in " + file.getFileName();
            }
        }
        busy = false;
    });
}

juce::String AudioToMidiProcessor::getStatus() const
{
    const juce::ScopedLock sl (lock);
    return status;
}

std::vector<a2m::Note> AudioToMidiProcessor::getNotes() const
{
    const juce::ScopedLock sl (lock);
    return notes;
}

bool AudioToMidiProcessor::writeMidiFile (const juce::File& dest) const
{
    const auto current = getNotes();
    if (current.empty())
        return false;

    constexpr int ppq = 960;
    const double bpm = hostBpm.load();
    const double ticksPerSec = ppq * bpm / 60.0;

    juce::MidiMessageSequence tempoTrack, noteTrack;
    tempoTrack.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / bpm)), 0.0);
    tempoTrack.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0.0);

    for (const auto& n : current)
    {
        const double on  = n.startSec * ticksPerSec;
        const double off = (n.startSec + n.lengthSec) * ticksPerSec;
        noteTrack.addEvent (juce::MidiMessage::noteOn  (1, n.midiNote, (juce::uint8) n.velocity), on);
        noteTrack.addEvent (juce::MidiMessage::noteOff (1, n.midiNote), off);
    }
    noteTrack.updateMatchedPairs();

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote (ppq);
    mf.addTrack (tempoTrack);
    mf.addTrack (noteTrack);

    dest.deleteFile();
    juce::FileOutputStream out (dest);
    return out.openedOk() && mf.writeTo (out);
}

juce::File AudioToMidiProcessor::writeTempMidiFile() const
{
    const auto src = getSourceFile();
    const auto base = src.getFileName().isNotEmpty() ? src.getFileNameWithoutExtension() : juce::String ("melody");
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                 .getChildFile ("AudioToMidi").getChildFile (base + ".mid");
    f.getParentDirectory().createDirectory();
    return writeMidiFile (f) ? f : juce::File();
}

void AudioToMidiProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("sourceFile", getSourceFile().getFullPathName(), nullptr);

    juce::ValueTree noteTree ("NOTES");
    for (const auto& n : getNotes())
    {
        juce::ValueTree v ("N");
        v.setProperty ("s", n.startSec, nullptr);
        v.setProperty ("l", n.lengthSec, nullptr);
        v.setProperty ("p", n.midiNote, nullptr);
        v.setProperty ("v", n.velocity, nullptr);
        noteTree.appendChild (v, nullptr);
    }
    state.removeChild (state.getChildWithName ("NOTES"), nullptr);
    state.appendChild (noteTree, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void AudioToMidiProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    std::vector<a2m::Note> restored;
    for (const auto& v : state.getChildWithName ("NOTES"))
        restored.push_back ({ (double) v["s"], (double) v["l"], (int) v["p"], (int) v["v"] });

    const juce::ScopedLock sl (lock);
    sourceFile = juce::File (state["sourceFile"].toString());
    notes = std::move (restored);
    if (! notes.empty())
        status = juce::String ((int) notes.size()) + " notes from " + sourceFile.getFileName();
    double end = 0.0;
    for (const auto& n : notes) end = juce::jmax (end, n.startSec + n.lengthSec);
    sourceLength = end;

    state.removeChild (state.getChildWithName ("NOTES"), nullptr);
    apvts.replaceState (state);
}

juce::AudioProcessorEditor* AudioToMidiProcessor::createEditor() { return new AudioToMidiEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AudioToMidiProcessor(); }
