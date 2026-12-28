#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Dsp.h"

struct Preset { const char* name; float drive, lo, hi, focus, focusDb; int mode; bool cab; float mix; };
static const Preset presets[] = {
    { "Voz calida",        10, 150,  9000, 2500,  3, 0, false, 0.6f  },
    { "Voz agresiva",      24, 250,  7000, 1800,  6, 1, false, 0.7f  },
    { "Piano suave",        8,  80, 10000,  800,  2, 3, false, 0.5f  },
    { "Piano en amplificador", 18, 100, 8000, 1200, 3, 0, true, 0.85f },
    { "Bajo gordo",        18,  90,  3000,  700,  4, 1, false, 0.65f },
    { "Bateria con pegada", 14, 60, 12000, 3500,  2, 3, false, 0.5f  },
    { "Guitarra high gain", 28, 100, 7000,  900,  4, 2, true,  1.0f  } };

class MarmolProcessor : public juce::AudioProcessor
{
public:
    juce::AudioProcessorValueTreeState apvts;
    SatEngine engine;

    MarmolProcessor()
        : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
          apvts (*this, nullptr, "STATE", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        auto f = [&l] (const char* id, const char* name, float a, float b, float def, float centre = 0)
        {
            juce::NormalisableRange<float> r (a, b, 0.01f);
            if (centre > 0) r.setSkewForCentre (centre);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, r, def));
        };
        f ("drive", "Drive", 0, 36, 10);
        f ("lo", "Satura desde", 20, 1000, 150, 150);
        f ("hi", "Satura hasta", 1000, 20000, 9000, 5000);
        f ("focus", "Foco", 100, 8000, 2500, 1000);
        f ("focusdb", "Fuerza del foco", -12, 12, 3);
        f ("mix", "Mix", 0, 1, 0.6f);
        f ("out", "Salida", -18, 18, 0);
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "mode", 1 }, "Amp",
                   juce::StringArray { "Tweed calido", "Britanico", "High gain", "Cinta" }, 0));
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "cab", 1 }, "Bocina", false));
        return l;
    }

    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    void set (const char* id, float v)
    {
        auto* p = apvts.getParameter (id);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }

    void apply (const Preset& p)
    {
        set ("drive", p.drive); set ("lo", p.lo); set ("hi", p.hi); set ("focus", p.focus);
        set ("focusdb", p.focusDb); set ("mode", (float) p.mode); set ("cab", p.cab ? 1.0f : 0.0f);
        set ("mix", p.mix); set ("out", 0);
    }

    void prepareToPlay (double sr, int block) override { engine.prepare (sr, block); maxBlock = block; setLatencySamples (engine.getLatency()); }
    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto o = l.getMainOutputChannelSet();
        return o == l.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo());
    }

    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        SatSettings s;
        s.driveDb = get ("drive"); s.loHz = get ("lo"); s.hiHz = get ("hi");
        s.focusHz = get ("focus"); s.focusDb = get ("focusdb"); s.mix = get ("mix");
        s.outDb = get ("out"); s.mode = (int) get ("mode"); s.cab = get ("cab") > 0.5f;

        // Algunos DAW mandan bloques mas grandes de lo anunciado
        for (int start = 0; start < b.getNumSamples(); start += maxBlock)
        {
            juce::AudioBuffer<float> part (b.getArrayOfWritePointers(), b.getNumChannels(), start,
                                           juce::jmin (maxBlock, b.getNumSamples() - start));
            engine.process (part, s);
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Marmol Sat"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& d) override
    {
        if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, d);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
            if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (juce::ValueTree::fromXml (*xml));
    }

private:
    int maxBlock = 512;
};

// ---------- Interfaz de marmol ----------
static const juce::Colour ink (0xff1c1a19), gold (0xffc9a45c), cream (0xfff3efe8);

static juce::Image makeMarble (int w, int h)
{
    juce::Image img (juce::Image::RGB, w, h, true);
    juce::Graphics g (img);
    g.setGradientFill ({ juce::Colour (0xfff4f2ee), 0, 0, juce::Colour (0xffd9d5cf), (float) w, (float) h, false });
    g.fillAll();
    juce::Random r (7); // semilla fija: las vetas siempre son iguales
    for (int i = 0; i < 90; ++i) // nubes
    {
        const float x = r.nextFloat() * w, y = r.nextFloat() * h, s = 40 + r.nextFloat() * 130;
        const auto c = juce::Colour (0xff8d8a88).withAlpha (0.07f);
        g.setGradientFill ({ c, x, y, c.withAlpha (0.0f), x + s / 2, y, true });
        g.fillEllipse (x - s / 2, y - s / 2, s, s);
    }
    for (int v = 0; v < 22; ++v) // vetas
    {
        juce::Point<float> p (r.nextFloat() * w * 1.3f - w * 0.3f, r.nextFloat() * h);
        float angle = 0.5f + r.nextFloat() * 0.4f;
        const float width = v < 5 ? 2.2f : 0.7f;
        const auto col = (v % 7 == 0 ? gold : juce::Colour (0xff5f5b59)).withAlpha (v < 5 ? 0.38f : 0.22f);
        for (int s = 0; s < 70; ++s)
        {
            angle += (r.nextFloat() - 0.5f) * 0.7f;
            angle = juce::jlimit (-0.2f, 1.5f, angle);
            const auto q = p + juce::Point<float> (std::cos (angle), std::sin (angle)) * 9.0f;
            g.setColour (col);
            g.drawLine ({ p, q }, width * (0.4f + r.nextFloat()));
            p = q;
        }
    }
    return img;
}

struct Look : juce::LookAndFeel_V4
{
    Look()
    {
        setColour (juce::Slider::textBoxTextColourId, ink);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::backgroundColourId, ink);
        setColour (juce::ComboBox::textColourId, cream);
        setColour (juce::ComboBox::outlineColourId, gold);
        setColour (juce::ComboBox::arrowColourId, gold);
        setColour (juce::PopupMenu::backgroundColourId, ink);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, gold);
        setColour (juce::ToggleButton::textColourId, ink);
        setColour (juce::ToggleButton::tickColourId, ink);
        setColour (juce::ToggleButton::tickDisabledColourId, ink);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float a0, float a1, juce::Slider&) override
    {
        auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (6);
        const float d = juce::jmin (area.getWidth(), area.getHeight()), rad = d / 2;
        const auto c = area.getCentre();
        const float angle = a0 + pos * (a1 - a0);

        g.setColour (juce::Colours::black.withAlpha (0.25f));
        g.fillEllipse (c.x - rad + 2, c.y - rad + 4, d, d);

        juce::Path arc;
        arc.addCentredArc (c.x, c.y, rad - 2, rad - 2, 0, a0, angle, true);
        g.setColour (gold);
        g.strokePath (arc, juce::PathStrokeType (3.5f));

        const float k = rad - 7;
        g.setGradientFill ({ juce::Colour (0xff4a4644), c.x - k, c.y - k, ink, c.x + k, c.y + k, false });
        g.fillEllipse (c.x - k, c.y - k, 2 * k, 2 * k);
        g.setColour (gold);
        g.drawEllipse (c.x - k, c.y - k, 2 * k, 2 * k, 1.5f);
        g.drawLine ({ c.getPointOnCircumference (k * 0.35f, angle), c.getPointOnCircumference (k * 0.9f, angle) }, 3.0f);
    }
};

// Grafica: zona dorada = frecuencias que saturan. Se puede arrastrar.
class BandView : public juce::Component, private juce::Timer
{
public:
    explicit BandView (MarmolProcessor& proc) : p (proc) { startTimerHz (30); }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (ink.withAlpha (0.93f)); g.fillRoundedRectangle (b, 8);
        g.setColour (gold); g.drawRoundedRectangle (b.reduced (1), 8, 1.5f);

        g.setFont (12.0f);
        for (float f : { 50.0f, 100.0f, 500.0f, 1000.0f, 5000.0f, 10000.0f })
        {
            g.setColour (cream.withAlpha (0.15f));
            g.drawVerticalLine ((int) toX (f), 4, b.getBottom() - 18);
            g.setColour (cream.withAlpha (0.6f));
            const auto label = f < 1000 ? juce::String ((int) f) : juce::String ((int) f / 1000) + "k";
            g.drawText (label, (int) toX (f) - 20, getHeight() - 18, 40, 14, juce::Justification::centred);
        }

        const float lo = p.get ("lo"), hi = p.get ("hi"), foc = p.get ("focus"), db = p.get ("focusdb");
        const float base = b.getHeight() * 0.55f, floorY = b.getBottom() - 20;
        juce::Path curve;
        curve.startNewSubPath (toX (lo), floorY);
        for (float x = toX (lo); x <= toX (hi); x += 2)
        {
            const float oct = std::log2 (toF (x) / foc);
            curve.lineTo (x, base - db * std::exp (-oct * oct * 1.4f) * 4.0f);
        }
        curve.lineTo (toX (hi), floorY);
        curve.closeSubPath();
        g.setColour (gold.withAlpha (0.35f)); g.fillPath (curve);
        g.setColour (gold); g.strokePath (curve, juce::PathStrokeType (2));
        g.setColour (cream); g.fillEllipse (toX (foc) - 6, base - db * 4.0f - 6, 12, 12);
        g.drawText ("Zona que satura: " + juce::String ((int) lo) + " - " + juce::String ((int) hi)
                    + " Hz  (arrastra los bordes o el punto)", 12, 8, getWidth() - 24, 16, juce::Justification::left);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const float x = (float) e.x;
        const float dl = std::abs (x - toX (p.get ("lo"))), dh = std::abs (x - toX (p.get ("hi")));
        const float df = std::abs (x - toX (p.get ("focus")));
        drag = (df <= dl && df <= dh) ? 2 : (dl < dh ? 0 : 1);
        for (auto* id : ids()) p.apvts.getParameter (id)->beginChangeGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float f = toF ((float) e.x);
        if (drag == 0) move ("lo", f);
        if (drag == 1) move ("hi", f);
        if (drag == 2) { move ("focus", f); move ("focusdb", (getHeight() * 0.55f - e.y) / 4.0f); }
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        for (auto* id : ids()) p.apvts.getParameter (id)->endChangeGesture();
        drag = -1;
    }

private:
    std::vector<const char*> ids() const
    {
        if (drag == 0) return { "lo" };
        if (drag == 1) return { "hi" };
        if (drag == 2) return { "focus", "focusdb" };
        return {};
    }
    void move (const char* id, float v)
    {
        auto* q = p.apvts.getParameter (id);
        const auto range = p.apvts.getParameterRange (id);
        q->setValueNotifyingHost (q->convertTo0to1 (juce::jlimit (range.start, range.end, v)));
    }
    float toX (float f) const { return (float) getWidth() * std::log (f / 20.0f) / std::log (1000.0f); }
    float toF (float x) const { return 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, x / (float) getWidth())); }
    void timerCallback() override { repaint(); }

    MarmolProcessor& p;
    int drag = -1;
};

class MarmolEditor : public juce::AudioProcessorEditor
{
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
public:
    explicit MarmolEditor (MarmolProcessor& proc) : AudioProcessorEditor (proc), p (proc), view (proc)
    {
        setLookAndFeel (&look);
        addAndMakeVisible (view);

        const char* ids[]   = { "drive", "lo", "hi", "focus", "focusdb", "mix", "out" };
        const char* names[] = { "DRIVE", "DESDE", "HASTA", "FOCO", "FUERZA", "MIX", "SALIDA" };
        for (int i = 0; i < 7; ++i)
        {
            auto& s = knobs[i];
            s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
            addAndMakeVisible (s);
            att[i] = std::make_unique<SA> (p.apvts, ids[i], s);
            s.textFromValueFunction = [i] (double v)
            {
                if (i == 5) return juce::String (juce::roundToInt (v * 100)) + " %";
                if (i >= 1 && i <= 3) return juce::String (juce::roundToInt (v)) + " Hz";
                return juce::String (v, 1) + " dB";
            };
            s.valueFromTextFunction = [i] (const juce::String& t) { return i == 5 ? t.getDoubleValue() / 100.0 : t.getDoubleValue(); };
            s.updateText();
            labels[i].setText (names[i], juce::dontSendNotification);
            labels[i].setJustificationType (juce::Justification::centred);
            labels[i].setColour (juce::Label::textColourId, ink);
            labels[i].setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
            addAndMakeVisible (labels[i]);
        }

        for (int i = 0; i < (int) std::size (presets); ++i) presetBox.addItem (presets[i].name, i + 1);
        presetBox.setTextWhenNothingSelected ("Elige un preset...");
        presetBox.onChange = [this] { const int i = presetBox.getSelectedItemIndex(); if (i >= 0) p.apply (presets[i]); };
        addAndMakeVisible (presetBox);

        modeBox.addItemList (p.apvts.getParameter ("mode")->getAllValueStrings(), 1);
        addAndMakeVisible (modeBox);
        modeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "mode", modeBox);

        cab.setButtonText ("Bocina de amp");
        addAndMakeVisible (cab);
        cabAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, "cab", cab);

        setSize (760, 470);
    }
    ~MarmolEditor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.drawImageAt (marble, 0, 0);
        g.setColour (gold); g.drawRect (getLocalBounds().reduced (6), 2);
        g.setColour (ink);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultSerifFontName(), 30.0f, juce::Font::plain)));
        g.drawText ("MARMOL SAT", 24, 16, 260, 36, juce::Justification::centredLeft);
    }

    void resized() override
    {
        presetBox.setBounds (300, 20, 210, 30);
        modeBox.setBounds (520, 20, 214, 30);
        view.setBounds (24, 66, 712, 210);
        cab.setBounds (600, 282, 140, 24);
        for (int i = 0; i < 7; ++i)
        {
            const int x = 24 + i * 102;
            labels[i].setBounds (x, 312, 100, 18);
            knobs[i].setBounds (x, 332, 100, 114);
        }
    }

private:
    MarmolProcessor& p;
    Look look;
    juce::Image marble = makeMarble (760, 470);
    BandView view;
    juce::Slider knobs[7];
    juce::Label labels[7];
    std::unique_ptr<SA> att[7];
    juce::ComboBox presetBox, modeBox;
    juce::ToggleButton cab;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> cabAtt;
};

juce::AudioProcessorEditor* MarmolProcessor::createEditor() { return new MarmolEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MarmolProcessor(); }
