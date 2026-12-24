#include <juce_audio_utils/juce_audio_utils.h>
#include "signalsmith-stretch/signalsmith-stretch.h"
#include "KeyDetector.h"

static const juce::StringArray notes { "C (Do)", "C# (Do#)", "D (Re)", "D# (Re#)", "E (Mi)", "F (Fa)",
                                       "F# (Fa#)", "G (Sol)", "G# (Sol#)", "A (La)", "A# (La#)", "B (Si)" };

class Processor : public juce::AudioProcessor
{
public:
    Processor() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

    bool load (const juce::File& f)
    {
        juce::AudioFormatManager formats; formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        // límite de 2 minutos: es para loops
        if (reader == nullptr || reader->lengthInSamples < 4096
            || (double) reader->lengthInSamples > reader->sampleRate * 120.0) return false;

        original.setSize (2, (int) reader->lengthInSamples);
        reader->read (&original, 0, original.getNumSamples(), 0, true, true);
        fileRate = reader->sampleRate;
        file = f;
        key = detectKey (original, fileRate);
        if (! hasProject) { target = key.root; targetMinor = key.minor; }
        render();
        return true;
    }

    // Camino más corto hasta la nota destino: entre -6 y +5 semitonos
    // Si el modo es distinto, apunta a la relativa (mismas notas): La menor <-> Do mayor
    int resultRoot() const
    {
        if (key.minor == targetMinor) return target;
        return (target + (key.minor ? 9 : 3)) % 12;
    }
    int semitones() const { return (resultRoot() - key.root + 18) % 12 - 6; }

    // "Escanear" el proyecto: detecta la tonalidad de un audio exportado de tu beat
    bool scanProject (const juce::File& f)
    {
        juce::AudioFormatManager formats; formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));
        if (reader == nullptr || reader->lengthInSamples < 4096) return false;
        const int n = (int) juce::jmin ((juce::int64) reader->lengthInSamples, (juce::int64) (reader->sampleRate * 120.0));
        juce::AudioBuffer<float> audio (2, n);
        reader->read (&audio, 0, n, 0, true, true);
        const auto k = detectKey (audio, reader->sampleRate);
        target = k.root; targetMinor = k.minor; hasProject = true;
        render();
        return true;
    }

    void render()
    {
        if (original.getNumSamples() == 0) return;
        juce::AudioBuffer<float> out;
        out.makeCopyOf (original);
        if (semitones() != 0)
        {
            signalsmith::stretch::SignalsmithStretch<float> stretch;
            stretch.presetDefault (2, (float) fileRate);
            stretch.setTransposeSemitones ((float) semitones());
            if (! stretch.exact (original.getArrayOfReadPointers(), original.getNumSamples(),
                                 out.getArrayOfWritePointers(), out.getNumSamples()))
                out.makeCopyOf (original);
        }
        const juce::SpinLock::ScopedLockType lock (mutex);
        shifted = std::move (out);
        position = 0;
    }

    juce::File exportWav() const
    {
        auto out = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                       .getChildFile ("StrangeKey");
        out.createDirectory();
        auto wav = out.getNonexistentChildFile (file.getFileNameWithoutExtension() + "_"
                       + notes[resultRoot()].upToFirstOccurrenceOf (" ", false, false) + (key.minor ? "m" : ""), ".wav");
        std::unique_ptr<juce::FileOutputStream> stream (wav.createOutputStream());
        if (stream == nullptr) return {};
        std::unique_ptr<juce::AudioFormatWriter> writer (
            juce::WavAudioFormat().createWriterFor (stream.get(), fileRate, 2, 24, {}, 0));
        if (writer == nullptr) return {};
        stream.release(); // ahora el writer es dueño del stream
        writer->writeFromAudioSampleBuffer (shifted, 0, shifted.getNumSamples());
        return wav;
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        buffer.clear();
        for (const auto m : midi)
        {
            if (m.getMessage().isNoteOn())  { position = 0; playing = true; }
            if (m.getMessage().isNoteOff()) playing = false;
        }
        const juce::SpinLock::ScopedTryLockType lock (mutex);
        const int length = shifted.getNumSamples();
        if (! lock.isLocked() || ! playing || length == 0) return;

        const double step = fileRate / getSampleRate();
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const int a = (int) position, b = (a + 1) % length;
            const float t = (float) (position - a);
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.setSample (ch, i, shifted.getSample (ch, a) * (1 - t) + shifted.getSample (ch, b) * t);
            position += step;
            if (position >= length) position -= length;
        }
    }

    void getStateInformation (juce::MemoryBlock& block) override
    {
        juce::XmlElement xml ("state");
        xml.setAttribute ("file", file.getFullPathName());
        xml.setAttribute ("root", key.root);
        xml.setAttribute ("minor", key.minor);
        xml.setAttribute ("target", target);
        xml.setAttribute ("targetMinor", targetMinor);
        xml.setAttribute ("hasProject", hasProject);
        copyXmlToBinary (xml, block);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
        {
            const juce::File f (xml->getStringAttribute ("file"));
            hasProject = xml->getBoolAttribute ("hasProject");
            target = xml->getIntAttribute ("target");
            targetMinor = xml->getBoolAttribute ("targetMinor");
            if (f.existsAsFile() && load (f))
            {
                key = { xml->getIntAttribute ("root"), xml->getBoolAttribute ("minor") };
                target = xml->getIntAttribute ("target");
                targetMinor = xml->getBoolAttribute ("targetMinor");
                render();
            }
        }
    }

    const juce::String getName() const override { return "StrangeKey"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    juce::File file;
    Key key;
    int target = 0;
    bool targetMinor = false, hasProject = false;
    std::atomic<bool> playing { false };

private:
    juce::AudioBuffer<float> original, shifted;
    juce::SpinLock mutex;
    double fileRate = 44100, position = 0;
};

class Editor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget
{
public:
    explicit Editor (Processor& p) : AudioProcessorEditor (p), proc (p)
    {
        for (int i = 0; i < 12; ++i)
        {
            original.addItem (notes[i] + " mayor", i + 1);
            original.addItem (notes[i] + " menor", i + 13);
            target.addItem (notes[i] + " mayor", i + 1);
            target.addItem (notes[i] + " menor", i + 13);
        }
        for (auto* c : std::initializer_list<juce::Component*> { &original, &target, &play, &drag, &scan, &l1, &l2 })
            addAndMakeVisible (c);

        original.onChange = [this] {
            const int id = original.getSelectedId() - 1;
            proc.key = { id % 12, id >= 12 };
            proc.render(); repaint();
        };
        target.onChange = [this] {
            const int id = target.getSelectedId() - 1;
            proc.target = id % 12; proc.targetMinor = id >= 12; proc.hasProject = true;
            proc.render(); repaint();
        };
        scan.onClick = [this] { chooseProject(); };
        play.onClick = [this] { proc.playing = ! proc.playing; };
        drag.addMouseListener (this, false);
        refresh();
        setSize (420, 350);
    }

    bool isInterestedInFileDrag (const juce::StringArray& f) override
    {
        return juce::File (f[0]).hasFileExtension ("wav;mp3;aif;aiff;flac;ogg");
    }
    void filesDropped (const juce::StringArray& f, int, int) override
    {
        if (! proc.load (juce::File (f[0])))
            juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                "StrangeKey", "No pude abrir ese audio (usa loops de menos de 2 minutos).");
        refresh();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != &drag || dragging || ! proc.file.existsAsFile()) return;
        const auto wav = proc.exportWav();
        if (wav == juce::File()) return;
        dragging = true;
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ wav.getFullPathName() }, false, this, [this] { dragging = false; });
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff15121f));
        g.setColour (juce::Colours::white);
        g.setFont (22.0f);
        g.drawText ("StrangeKey", 0, 12, getWidth(), 30, juce::Justification::centred);
        g.setFont (15.0f);
        const bool has = proc.file.existsAsFile();
        g.drawText (has ? proc.file.getFileName() : "Arrastra aqui tu loop",
                    20, 52, getWidth() - 40, 24, juce::Justification::centred);
        if (has)
            g.drawText (juce::String (proc.semitones()) + " semitonos", 20, 170, getWidth() - 40, 24,
                        juce::Justification::centred);
    }

    void resized() override
    {
        l1.setBounds (20, 90, 180, 24);    original.setBounds (20, 116, 180, 30);
        l2.setBounds (220, 90, 180, 24);   target.setBounds (220, 116, 180, 30);
        play.setBounds (20, 210, 180, 44); drag.setBounds (220, 210, 180, 44);
        scan.setBounds (20, 274, 380, 44);
    }

private:
    // Función aparte: MSVC confunde "this" dentro de lambdas anidadas en el constructor
    void chooseProject()
    {
        chooser = std::make_unique<juce::FileChooser> ("Elige un audio de tu proyecto", juce::File(), "*.wav;*.mp3;*.aif;*.flac;*.ogg");
        juce::Component::SafePointer<Editor> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe] (const juce::FileChooser& fc)
            {
                if (safe != nullptr && safe->proc.scanProject (fc.getResult()))
                    safe->refresh();
            });
    }

    void refresh()
    {
        if (proc.file.existsAsFile())
            original.setSelectedId (proc.key.root + (proc.key.minor ? 13 : 1), juce::dontSendNotification);
        if (proc.file.existsAsFile() || proc.hasProject)
            target.setSelectedId (proc.target + (proc.targetMinor ? 13 : 1), juce::dontSendNotification);
        repaint();
    }

    Processor& proc;
    juce::ComboBox original, target;
    juce::TextButton play { "Play / Stop" }, drag { "Arrastrar WAV" }, scan { "Escanear proyecto (elegir audio)" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Label l1 { {}, "Tonalidad detectada" }, l2 { {}, "Tonalidad del proyecto" };
    bool dragging = false;
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
