#pragma once
// Motor de sonido: solo satura la banda elegida; el resto pasa limpio.
struct SatSettings
{
    float driveDb = 12, loHz = 100, hiHz = 8000, focusHz = 1000, focusDb = 0, mix = 1, outDb = 0;
    int mode = 0;
    bool cab = false;
};

class SatEngine
{
    using Coef = juce::dsp::IIR::Coefficients<float>;
    using Iir  = juce::dsp::IIR::Filter<float>;
    using LR   = juce::dsp::LinkwitzRileyFilter<float>;

    struct Channel
    {
        LR split1, split2, lowAp;
        Iir pre, post, dc, cabHp, cabLp;
        juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay { 512 }, midDelay { 512 };
    };

    Channel ch[2];
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    juce::AudioBuffer<float> mid, midRef, dry;
    juce::SmoothedValue<float> drive, mix, out;
    double sr = 44100;
    int latency = 0;

    static float shape (int mode, float x)
    {
        switch (mode)
        {
            case 0:  return std::tanh (x + 0.3f) - std::tanh (0.3f);          // Tweed: calido, asimetrico
            case 1:  return x / std::pow (1.0f + std::pow (std::abs (x), 2.5f), 0.4f); // Britanico
            case 2:  return std::tanh (3.0f * std::tanh (1.5f * x));          // High gain
            default: return x / (1.0f + std::abs (x));                        // Cinta: suave
        }
    }

public:
    void prepare (double sampleRate, int blockSize)
    {
        sr = sampleRate;
        os = std::make_unique<juce::dsp::Oversampling<float>> (2, 2,
                 juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        os->initProcessing ((size_t) blockSize);
        latency = juce::roundToInt (os->getLatencyInSamples());

        juce::dsp::ProcessSpec spec { sr, (juce::uint32) blockSize, 1 };
        for (auto& c : ch)
        {
            for (LR* f : { &c.split1, &c.split2, &c.lowAp }) f->prepare (spec);
            c.lowAp.setType (juce::dsp::LinkwitzRileyFilterType::allpass);
            c.pre.coefficients   = Coef::makePeakFilter (sr, 1000.0f, 0.8f, 1.0f);
            c.post.coefficients  = Coef::makePeakFilter (sr, 1000.0f, 0.8f, 1.0f);
            c.dc.coefficients    = Coef::makeFirstOrderHighPass (sr, 8.0f);
            c.cabHp.coefficients = Coef::makeHighPass (sr, 90.0f);
            c.cabLp.coefficients = Coef::makeLowPass (sr, 5000.0f);
            for (Iir* f : { &c.pre, &c.post, &c.dc, &c.cabHp, &c.cabLp }) f->reset();
            for (auto* d : { &c.dryDelay, &c.midDelay }) { d->prepare (spec); d->setDelay ((float) latency); }
        }
        mid.setSize (2, blockSize); midRef.setSize (2, blockSize); dry.setSize (2, blockSize);
        drive.reset (sr * 4, 0.03); mix.reset (sr, 0.03); out.reset (sr, 0.03);
    }

    int getLatency() const { return latency; }

    void process (juce::AudioBuffer<float>& buf, const SatSettings& s)
    {
        const int n = buf.getNumSamples();
        const int nc = juce::jmin (2, buf.getNumChannels());
        const float top = (float) sr * 0.45f;
        const float lo = juce::jlimit (20.0f, top, s.loHz);
        const float hi = juce::jlimit (lo, top, s.hiHz);
        const float fg = juce::Decibels::decibelsToGain (s.focusDb);

        mid.clear();
        for (int c = 0; c < nc; ++c)
        {
            auto& k = ch[c];
            k.split1.setCutoffFrequency (lo);
            k.split2.setCutoffFrequency (hi);
            k.lowAp.setCutoffFrequency (hi);
            const float focus = juce::jmin (s.focusHz, top);
            *k.pre.coefficients  = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter (sr, focus, 0.8f, fg);
            *k.post.coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter (sr, focus, 0.8f, 1.0f / fg);

            for (int i = 0; i < n; ++i)
            {
                float low, rest, m, high;
                k.split1.processSample (0, buf.getSample (c, i), low, rest);
                k.split2.processSample (0, rest, m, high);
                low = k.lowAp.processSample (0, low);

                k.dryDelay.pushSample (0, low + m + high);
                dry.setSample (c, i, k.dryDelay.popSample (0));
                k.midDelay.pushSample (0, m);
                midRef.setSample (c, i, k.midDelay.popSample (0));
                mid.setSample (c, i, k.pre.processSample (m));
            }
        }

        juce::dsp::AudioBlock<float> block (mid.getArrayOfWritePointers(), 2, (size_t) n);
        auto up = os->processSamplesUp (block);
        drive.setTargetValue (juce::Decibels::decibelsToGain (s.driveDb));
        const float ref = 0.25f; // -12 dBFS: nivel que se mantiene al subir el drive
        float g = drive.getCurrentValue(), comp = 1.0f;
        for (size_t i = 0; i < up.getNumSamples(); ++i)
        {
            g = drive.getNextValue();
            if (i % 32 == 0) comp = ref / std::abs (shape (s.mode, g * ref));
            for (int c = 0; c < 2; ++c)
                up.getChannelPointer ((size_t) c)[i] = shape (s.mode, g * up.getChannelPointer ((size_t) c)[i]) * comp;
        }
        os->processSamplesDown (block);

        mix.setTargetValue (s.mix);
        out.setTargetValue (juce::Decibels::decibelsToGain (s.outDb));
        for (int i = 0; i < n; ++i)
        {
            const float m = mix.getNextValue(), o = out.getNextValue();
            for (int c = 0; c < nc; ++c)
            {
                auto& k = ch[c];
                float wet = k.post.processSample (k.dc.processSample (mid.getSample (c, i)));
                const float cabbed = k.cabLp.processSample (k.cabHp.processSample (wet));
                if (s.cab) wet = cabbed;
                buf.setSample (c, i, (dry.getSample (c, i) + m * (wet - midRef.getSample (c, i))) * o);
            }
        }
    }
};
