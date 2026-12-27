#pragma once
#include <JuceHeader.h>
enum Mode { OneShot, Gate, Toggle, Loop };
struct Sample { juce::AudioBuffer<float> data; double rate = 44100; std::atomic<int> users{0}; };
struct Command { int type = 0, pad = 0, mode = 0; bool mono = true; Sample* s = nullptr;
                 float gain = 1, semis = 0, start = 0, end = 1; };   // type: 0 play, 1 release, 2 stop all

class Engine : public juce::AudioIODeviceCallback {
public:
    std::atomic<float> volume{1}, semitones{0}, position{0};
    std::atomic<bool> paused{false};
    std::atomic<int> active{0}, watched{0};
    juce::CriticalSection recLock;
    juce::AudioFormatWriter::ThreadedWriter* recorder = nullptr;

    void push(const Command& c) {
        const juce::ScopedLock l(producers);      // only producers lock; audio never does
        auto w = fifo.write(1);
        if (w.blockSize1 > 0) { if (c.s) c.s->users++; queue[(size_t) w.startIndex1] = c; }
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* d) override { sr = d->getCurrentSampleRate(); }
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* out, int channels, int n,
                                          const juce::AudioIODeviceCallbackContext&) override {
        juce::ScopedNoDenormals noDenormals;
        for (int c = 0; c < channels; ++c) juce::FloatVectorOperations::clear(out[c], n);
        if (channels < 1) return;
        { auto r = fifo.read(fifo.getNumReady()); r.forEach([this](int i) { handle(queue[(size_t) i]); }); }
        const float step = (float) (1.0 / (0.004 * sr));
        const float global = semitones, target = paused ? 0.0f : 1.0f, vol = volume;
        for (int i = 0; i < n; ++i) {
            pauseGain += juce::jlimit(-step, step, target - pauseGain);
            if (pauseGain <= 0) continue;
            float l = 0, r = 0;
            for (auto& v : voices) {
                if (! v.s) continue;
                auto& b = v.s->data;
                const double inc = v.s->rate / sr * std::pow(2.0, (v.c.semis + global) / 12.0);
                const double len = b.getNumSamples(), a = v.c.start * len, z = v.c.end * len;
                v.holdGain = juce::jlimit(0.0f, 1.0f, v.holdGain + (v.hold ? -step : step));
                if (v.hold && v.holdGain <= 0) continue;   // paused: position is kept
                v.env += v.releasing ? -step : step;
                v.env = juce::jmin(v.env, 1.0f);
                if (v.pos >= z && v.c.mode == Loop) v.pos = a;
                if (v.env <= 0 || v.pos >= z - 1) { end(v); continue; }
                const int p = (int) v.pos; const float f = (float) (v.pos - p);
                const float tail = v.c.mode == Loop ? 1.0f : (float) juce::jmin(1.0, (z - v.pos) / (inc * 128));
                const float g = v.env * v.c.gain * tail * v.holdGain;
                auto read = [&](int ch) { auto* d = b.getReadPointer(ch); return d[p] + f * (d[p + 1] - d[p]); };
                l += g * read(0); r += g * read(b.getNumChannels() > 1 ? 1 : 0);
                if (v.c.pad == watched) position = (float) (v.pos / len);
                v.pos += inc;
            }
            auto soft = [](float x) { float m = std::abs(x); return m <= 0.9f ? x
                : std::copysign(0.9f + 0.1f * std::tanh((m - 0.9f) * 10.0f), x); };
            out[0][i] = soft(l * vol * pauseGain);
            if (channels > 1) out[1][i] = soft(r * vol * pauseGain);
        }
        int count = 0; for (auto& v : voices) count += v.s != nullptr; active = count;
        const juce::ScopedTryLock t(recLock);
        if (t.isLocked() && recorder && channels > 1) recorder->write(out, n);
    }
private:
    struct Voice { Sample* s = nullptr; Command c; double pos = 0; float env = 0; bool releasing = false; uint64_t age = 0; bool hold = false; float holdGain = 1; };
    std::array<Voice, 64> voices; std::array<Command, 512> queue;
    juce::AbstractFifo fifo{512}; juce::CriticalSection producers;
    double sr = 44100; float pauseGain = 1; uint64_t counter = 0;
    void end(Voice& v) { v.s->users--; v.s = nullptr; }
    void handle(const Command& c) {
        auto mine = [&](const Voice& v) { return v.s && v.c.pad == c.pad && ! v.releasing; };
        if (c.type == 3) { for (auto& v : voices) if (mine(v)) v.hold = true; return; }
        if (c.type == 4) {   // play: resume if possible, otherwise start
            bool found = false;
            for (auto& v : voices) if (mine(v)) { v.hold = false; found = true; }
            if (found) { if (c.s) c.s->users--; return; }
        }
        bool stopped = false;
        for (auto& v : voices)
            if (v.s && (c.type == 2 || (v.c.pad == c.pad && (c.type == 1 || c.mono || c.mode >= Toggle)))) {
                if (v.hold) { end(v); continue; }
                stopped |= ! v.releasing; v.releasing = true;
            }
        if ((c.type != 0 && c.type != 4) || ! c.s) return;
        if (stopped && c.mode >= Toggle) { c.s->users--; return; }   // second press stops
        Voice* best = &voices[0];
        for (auto& v : voices) { if (! v.s) { best = &v; break; } if (v.age < best->age) best = &v; }
        if (best->s) end(*best);
        *best = { c.s, c, (double) c.start * c.s->data.getNumSamples(), 0, false, ++counter };
    }
};
