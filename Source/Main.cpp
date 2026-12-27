#include <JuceHeader.h>
#include <windows.h>
#include "BinaryData.h"
#include "Engine.h"
static juce::String U(const char* s) { return juce::String::fromUTF8(s); }
constexpr int N = 48, STOP = 44, REC = 45, SHIFT = 46, EDIT = 47;
// Physical scan codes: same key positions on Spanish and US keyboards
static const int scan[N] = {2,3,4,5,6,7,8,9,10,11,12,13, 16,17,18,19,20,21,22,23,24,25,26,27,
    30,31,32,33,34,35,36,37,38,39,40,43, 44,45,46,47,48,49,50,51,57,53,42,29};
static const char* keys[N] = {"1","2","3","4","5","6","7","8","9","0","-","=","Q","W","E","R","T","Y","U","I","O","P","[","]",
    "A","S","D","F","G","H","J","K","L","Ñ",";","'","Z","X","C","V","B","N","M",",","■","●","Shift","Ctrl"};
struct Pad { juce::String name; juce::File file; std::shared_ptr<Sample> s; int mode = OneShot; bool mono = true;
             float gain = 1, semis = 0, cents = 0, start = 0, end = 1; };

class Main : public juce::Component, public juce::FileDragAndDropTarget,
             private juce::Timer, private juce::HighResolutionTimer {
public:
    Main() {
        const char* special[] = {"Agua","Lluvia","Trueno","Ambiente"};
        const char* extra[] = {"Intro","Loop","Drone","Textura"};
        for (int i = 0; i < N; ++i) {
            auto& n = pads[i].name;
            if (i < 4) n = "Efecto " + juce::String(i + 1);
            else if (i < 8) n = "Voz " + juce::String(i - 3);
            else if (i < 12) n = special[i - 8];
            else if (i < 20) n = U("Música ") + juce::String(i - 11);
            else if (i < 24) n = extra[i - 20];
            else if (i < 36) n = U("Afirmación ") + juce::String(i - 23);
            else if (i < 44) n = "Especial " + juce::String(i - 35);
        }
        pads[STOP].name = "Stop"; pads[REC].name = U("Grabación"); pads[SHIFT].name = "Shift+Pad"; pads[EDIT].name = "Modo Edit";
        formats.registerBasicFormats();
        dm.initialiseWithDefaultDevices(0, 2); dm.addAudioCallback(&engine);
        for (auto* c : { &mode, &buffer, &rate, &device }) addAndMakeVisible(c);
        mode.addItem("Teclado como Pad", 1); mode.addItem(U("Modo edición"), 2); mode.setSelectedId(1);
        mode.onChange = [this] { editing = mode.getSelectedId() == 2; };
        for (int b : {32,64,128,256,512,1024}) buffer.addItem(juce::String(b) + " samples", b);
        for (int r : {44100,48000,88200,96000}) rate.addItem(juce::String(r) + " Hz", r);
        buffer.onChange = [this] { setup(buffer.getSelectedId(), 0, {}); };
        rate.onChange = [this] { setup(0, rate.getSelectedId(), {}); };
        device.onChange = [this] { setup(0, 0, device.getText()); };
        button(0, U("▶ Activar"), {1130,192,184,62}, [this] { engine.paused = false; dm.restartLastAudioDevice(); });
        button(1, U("❚❚ Pausa"), {1323,192,168,62}, [this] { engine.paused = ! engine.paused; });
        button(2, U("⚙ Ajustes"), {1500,192,170,62}, [this] { settings(); });
        button(3, "Asignar Muestras", {14,590,203,48}, [this] { choose(selected, true); });
        button(4, "Guardar Preset", {230,590,180,48}, [this] { preset(true); });
        button(5, "Cargar Preset", {422,590,172,48}, [this] { preset(false); });
        buttons[0].setColour(juce::TextButton::buttonColourId, juce::Colour(0xff087a20));
        slider(vol, {760,592,260,44}, 0, 100, 100, " %", [this] { engine.volume = (float) vol.getValue() / 100; });
        auto tune = [this] { engine.semitones = (float) (tone.getValue() + fine.getValue() / 100); };
        slider(tone, {1095,592,245,44}, -24, 24, 0, " st", tune);
        slider(fine, {1450,592,215,44}, -100, 100, 0, " ct", tune);
        setSize(1691, 930); refreshDevices(); startTimerHz(30); juce::HighResolutionTimer::startTimer(1);
    }
    ~Main() override {
        juce::HighResolutionTimer::stopTimer(); record(false); dm.removeAudioCallback(&engine);
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff050a1c));
        g.drawImage(logo, juce::Rectangle<float>(8, 8, 1110, 254));
        g.drawImage(sign, juce::Rectangle<float>(1230, 862, 450, 58));
        auto text = [&](juce::String t, int x, int y, int w, int h, float size) {
            g.setColour(juce::Colours::white); g.setFont(juce::FontOptions(size, juce::Font::bold));
            g.drawFittedText(t, x, y, w, h, juce::Justification::centred, 2); };
        auto panel = [&](juce::Rectangle<float> r, juce::Colour fill) {
            g.setColour(fill); g.fillRoundedRectangle(r, 8);
            g.setColour(juce::Colour(0xff1f6fff)); g.drawRoundedRectangle(r, 8, 2); };
        auto dark = juce::Colour(0xff0a1230);
        panel({1122,34,550,150}, dark);
        text("Modo de Trabajo:", 1134,40,240,24,17); text("Buffer:", 1134,112,240,24,17);
        text("Latencia / Frecuencia / Salida:", 1395,36,270,22,16);
        juce::String lat = "Sin dispositivo";
        if (auto* d = dm.getCurrentAudioDevice())
            lat = juce::String((d->getOutputLatencyInSamples()) * 1000.0 / d->getCurrentSampleRate(), 1)
                  + " ms  (buffer " + juce::String(d->getCurrentBufferSizeSamples()) + ")";
        text(U("⚡ ") + lat, 1395,60,270,38,20);
        for (int i = 0; i < N; ++i) {
            auto r = bounds(i);
            juce::Colour c(i < 4 ? 0xff0a4fd0 : i < 8 ? 0xff7a0ac0 : i < 12 ? 0xff0797b0 : i < 20 ? 0xff12a012
                : i < 22 ? 0xffb09a00 : i < 24 ? 0xffd05a00 : i < 36 ? 0xffc0106a : i < 40 ? 0xff06a050
                : i < 44 ? 0xff1040d8 : 0xff343a50);
            const bool lit = down[i] || (i == REC && writer != nullptr) || (i == EDIT && editing);
            g.setColour(c.withAlpha(0.35f)); g.fillRoundedRectangle(r.expanded(4), 10);
            g.setGradientFill({ c.brighter(lit ? 1.2f : 0.3f), r.getX(), r.getY(), c.darker(0.4f), r.getX(), r.getBottom(), false });
            g.fillRoundedRectangle(r, 8);
            g.setColour(i == selected ? juce::Colours::white : c.brighter(1.0f)); g.drawRoundedRectangle(r, 8, i == selected ? 4.0f : 2.0f);
            auto q = r.toNearestInt();
            text(U(keys[i]), q.getX(), q.getY() + (i < STOP ? 3 : 8), q.getWidth(), 26, 23);
            const juce::ScopedLock l(lock);
            text(pads[i].s ? pads[i].file.getFileNameWithoutExtension() : pads[i].name, q.getX() + 4, q.getY() + (i < STOP ? 29 : 40), q.getWidth() - 8, i < STOP ? 22 : 28, 16);
            if (i < STOP) {
                auto a = playArea(i), b = pauseArea(i);
                g.setColour(juce::Colours::black.withAlpha(0.35f));
                g.fillRoundedRectangle(a, 4); g.fillRoundedRectangle(b, 4);
                g.setColour(juce::Colours::white);
                juce::Path tri; tri.addTriangle(a.getX() + 12, a.getY() + 3, a.getX() + 12, a.getBottom() - 3, a.getX() + 23, a.getCentreY());
                g.fillPath(tri);
                g.fillRect(b.getX() + 11, b.getY() + 3, 4.0f, 11.0f); g.fillRect(b.getX() + 19, b.getY() + 3, 4.0f, 11.0f);
            }
        }
        text("Volumen General", 610,590,145,48,16); text("Tono", 1030,590,60,48,17); text(U("Afinación"), 1350,590,95,48,17);
        panel({14,650,268,190}, dark); panel({294,650,1378,190}, juce::Colours::black);
        const juce::ScopedLock l(lock);
        auto& p = pads[selected];
        const double secs = p.s ? p.s->data.getNumSamples() / p.s->rate : 0;
        text("Vista de Forma de Onda\n" + p.name, 20,660,256,60,17);
        text(U("Duración: ") + juce::String(secs, 3) + U(" s\nPosición: ") + juce::String(secs * engine.position, 3) + " s", 20,740,256,70,17);
        if (! p.s) { text("Clic derecho en un pad o arrastra un archivo", 294,650,1378,190,22); return; }
        g.setColour(juce::Colour(0xff18e8ff));
        const int len = p.s->data.getNumSamples();
        for (int x = 0; x < 1360; ++x) {
            const int a = (int) ((int64_t) x * len / 1360);
            auto mm = p.s->data.findMinMax(0, a, juce::jmax(1, juce::jmin(len - a, len / 1360)));
            g.drawVerticalLine(303 + x, 745 - 88 * juce::jmin(1.0f, mm.getEnd()), 746 - 88 * juce::jmax(-1.0f, mm.getStart()));
        }
        g.setColour(juce::Colours::black.withAlpha(0.65f));
        g.fillRect(303.0f, 652.0f, 1360 * p.start, 186.0f); g.fillRect(303 + 1360 * p.end, 652.0f, 1360 * (1 - p.end), 186.0f);
        g.setColour(juce::Colours::white); g.fillRect(303 + 1360 * engine.position.load(), 652.0f, 2.0f, 186.0f);
        juce::String status = engine.paused ? "Pausa" : writer ? "Grabando" : "Listo";
        text("Teclado: QWERTY", 14,862,250,52,18); text("Estado: " + status, 280,862,190,52,18);
        text(U("Modo: Baja Latencia"), 475,862,215,52,18);
        text("CPU: " + juce::String(dm.getCpuUsage() * 100, 1) + "%   Voces: " + juce::String(engine.active.load()), 700,862,420,52,18);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        dragFrom = -1;
        if (e.y > 650 && e.y < 840 && e.x > 294) { dragFrom = juce::jlimit(0.0f, 1.0f, (e.x - 303) / 1360.0f); return; }
        const int i = hit(e.getPosition()); if (i < 0) return;
        if (e.mods.isPopupMenu()) { if (i < STOP) menu(i); return; }
        if (i < STOP && playArea(i).contains(e.position)) return transport(i, 4);
        if (i < STOP && pauseArea(i).contains(e.position)) return transport(i, 3);
        held = i; press(i, e.mods.isShiftDown());
    }
    void mouseDrag(const juce::MouseEvent& e) override {       // drag on waveform = start/end region
        if (dragFrom < 0 || std::abs(e.getDistanceFromDragStartX()) < 5) return;
        const float x = juce::jlimit(0.0f, 1.0f, (e.x - 303) / 1360.0f);
        const juce::ScopedLock l(lock);
        pads[selected].start = juce::jmin(x, dragFrom); pads[selected].end = juce::jmax(x, dragFrom);
    }
    void mouseUp(const juce::MouseEvent&) override { if (held >= 0) release(held); held = -1; }
    bool isInterestedInFileDrag(const juce::StringArray&) override { return true; }
    void filesDropped(const juce::StringArray& f, int x, int y) override {
        int i = hit({x, y}); if (i < 0) return;
        for (auto& path : f) if (i < STOP) load(i++, juce::File(path));
    }
private:
    juce::AudioDeviceManager dm; juce::AudioFormatManager formats; Engine engine;
    Pad pads[N]; juce::CriticalSection lock; std::vector<std::shared_ptr<Sample>> pool;
    std::atomic<bool> down[N]{}, editing{false}; std::atomic<int> selected{0}, pendingRec{0}; std::atomic<HWND> window{nullptr};
    int held = -1; float dragFrom = -1; bool keyState[N]{};
    juce::ComboBox mode, buffer, rate, device; juce::TextButton buttons[6]; juce::Slider vol, tone, fine;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TimeSliceThread disk{"rec"}; std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::Image logo = juce::ImageCache::getFromMemory(BinaryData::logo_png, BinaryData::logo_pngSize);
    juce::Image sign = juce::ImageCache::getFromMemory(BinaryData::firma_png, BinaryData::firma_pngSize);

    static juce::Rectangle<float> bounds(int i) { return { 18 + (i % 12) * 138.6f, 269 + (i / 12) * 80.0f, 130, 72 }; }
    static juce::Rectangle<float> playArea(int i) { auto r = bounds(i); return { r.getX() + 5, r.getBottom() - 20, 34, 17 }; }
    static juce::Rectangle<float> pauseArea(int i) { auto r = bounds(i); return { r.getRight() - 39, r.getBottom() - 20, 34, 17 }; }
    void transport(int i, int type) {
        const juce::ScopedLock l(lock); auto& p = pads[i];
        selected = i; engine.watched = i;
        if (type == 3) engine.push({3, i});
        else if (p.s) engine.push({4, i, p.mode, p.mono, p.s.get(), p.gain, p.semis + p.cents / 100, p.start, p.end});
    }
    int hit(juce::Point<int> p) { for (int i = 0; i < N; ++i) if (bounds(i).contains(p.toFloat())) return i; return -1; }
    void press(int i, bool shift) {   // called from UI and keyboard threads
        down[i] = true;
        if (i == STOP) engine.push({2});
        else if (i == REC) pendingRec++;
        else if (i == EDIT) editing = ! editing;
        else if (i < STOP) {
            const juce::ScopedLock l(lock); auto& p = pads[i];
            selected = i; engine.watched = i;
            if (shift) engine.push({1, i});
            else if (p.s && ! editing)
                engine.push({0, i, p.mode, p.mono, p.s.get(), p.gain, p.semis + p.cents / 100, p.start, p.end});
        }
    }
    void release(int i) {
        down[i] = false;
        const juce::ScopedLock l(lock);
        if (i < STOP && pads[i].mode == Gate) engine.push({1, i});
    }
    void hiResTimerCallback() override {   // 1 ms poll, only while the main window has focus
        const bool focus = window.load() != nullptr && GetForegroundWindow() == window.load() && ! (GetAsyncKeyState(VK_MENU) & 0x8000);
        for (int i = 0; i < N; ++i) {
            const bool now = focus && (GetAsyncKeyState((int) MapVirtualKeyW((UINT) scan[i], MAPVK_VSC_TO_VK_EX)) & 0x8000);
            if (now == keyState[i]) continue;
            keyState[i] = now;
            if (now) press(i, keyState[SHIFT]); else release(i);
        }
    }
    void timerCallback() override {
        if (auto* peer = getPeer()) window = (HWND) peer->getNativeHandle();
        if (pendingRec.exchange(0) % 2) record(writer == nullptr);
        std::erase_if(pool, [](auto& s) { return s.use_count() == 1 && s->users == 0; });
        repaint();
    }
    void button(int i, juce::String t, juce::Rectangle<int> r, std::function<void()> f) {
        auto& b = buttons[i]; b.setButtonText(t); b.setBounds(r); b.onClick = f;
        b.setWantsKeyboardFocus(false); addAndMakeVisible(b);
    }
    void slider(juce::Slider& s, juce::Rectangle<int> r, double a, double b, double v, const char* suffix, std::function<void()> f) {
        s.setRange(a, b, 1); s.setValue(v); s.setTextValueSuffix(suffix); s.setBounds(r);
        s.setDoubleClickReturnValue(true, v); s.onValueChange = f; addAndMakeVisible(s);
    }
    void error(juce::String m) { juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon, "Deejaycito", m); }
    void refreshDevices() {
        mode.setBounds(1134,66,240,44); buffer.setBounds(1134,138,240,40);
        device.setBounds(1395,138,268,40); rate.setBounds(1395,100,268,34);
        device.clear(juce::dontSendNotification);
        if (auto* t = dm.getCurrentDeviceTypeObject()) device.addItemList(t->getDeviceNames(false), 1);
        if (auto* d = dm.getCurrentAudioDevice()) {
            device.setText(d->getName(), juce::dontSendNotification);
            buffer.setText(juce::String(d->getCurrentBufferSizeSamples()) + " samples", juce::dontSendNotification);
            rate.setSelectedId((int) d->getCurrentSampleRate(), juce::dontSendNotification);
        }
    }
    void setup(int size, int hz, juce::String name) {
        auto s = dm.getAudioDeviceSetup();
        if (size > 0) s.bufferSize = size;
        if (hz > 0) s.sampleRate = hz;
        if (name.isNotEmpty()) s.outputDeviceName = name;
        auto e = dm.setAudioDeviceSetup(s, true);
        if (e.isNotEmpty()) error(e);
        else if (size > 0 && dm.getCurrentAudioDevice() && dm.getCurrentAudioDevice()->getCurrentBufferSizeSamples() != size)
            error("El dispositivo no admite ese buffer; se ha usado uno compatible.");
        refreshDevices();
    }
    void settings() {
        auto* c = new juce::AudioDeviceSelectorComponent(dm, 0, 0, 2, 2, false, false, true, false);
        c->setSize(520, 420);
        juce::DialogWindow::LaunchOptions o; o.content.setOwned(c); o.dialogTitle = "Ajustes de audio"; o.launchAsync();
    }
    void load(int i, juce::File f) {
        std::unique_ptr<juce::AudioFormatReader> r(formats.createReaderFor(f));
        if (! r || r->lengthInSamples < 2 || r->lengthInSamples > 100000000) return error("No se pudo cargar " + f.getFileName());
        auto s = std::make_shared<Sample>(); s->rate = r->sampleRate;
        s->data.setSize((int) juce::jmin(2u, r->numChannels), (int) r->lengthInSamples);
        r->read(&s->data, 0, (int) r->lengthInSamples, 0, true, true);
        pool.push_back(s);
        const juce::ScopedLock l(lock);
        engine.push({1, i}); pads[i].s = s; pads[i].file = f; pads[i].start = 0; pads[i].end = 1; selected = i; engine.watched = i;
    }
    void choose(int first, bool many) {
        chooser = std::make_unique<juce::FileChooser>("Cargar samples", juce::File(), "*.wav;*.mp3;*.flac;*.aif;*.aiff");
        int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
        if (many) flags |= juce::FileBrowserComponent::canSelectMultipleItems;
        chooser->launchAsync(flags, [this, first](const juce::FileChooser& c) {
            int i = first; for (auto& f : c.getResults()) if (i < STOP) load(i++, f); });
    }
    void menu(int i) {
        selected = i; engine.watched = i; auto& p = pads[i];
        juce::PopupMenu m, modes, gain, semi, cent;
        m.addItem(1, "Cargar / reemplazar sample"); m.addItem(2, "Eliminar sample"); m.addItem(3, "Renombrar pad");
        const char* names[] = {"One Shot","Gate","Toggle","Loop"};
        for (int k = 0; k < 4; ++k) modes.addItem(10 + k, names[k], true, p.mode == k);
        for (int v = 0; v <= 150; v += 25) gain.addItem(1000 + v, juce::String(v) + " %", true, juce::roundToInt(p.gain * 100) == v);
        for (int v = -12; v <= 12; ++v) semi.addItem(2000 + v, juce::String(v) + " st", true, (int) p.semis == v);
        for (int v = -50; v <= 50; v += 10) cent.addItem(3000 + v, juce::String(v) + " ct", true, (int) p.cents == v);
        m.addSubMenu(U("Modo de reproducción"), modes); m.addItem(4, U("Monofónico"), true, p.mono);
        m.addSubMenu("Volumen", gain); m.addSubMenu("Tono", semi); m.addSubMenu(U("Afinación"), cent);
        m.showMenuAsync({}, [this, i](int r) {
            if (r == 1) return choose(i, false);
            if (r == 3) return rename(i);
            const juce::ScopedLock l(lock); auto& q = pads[i];
            if (r == 2) { engine.push({1, i}); q.s.reset(); q.file = juce::File(); }
            else if (r == 4) q.mono = ! q.mono;
            else if (r >= 10 && r < 14) { engine.push({1, i}); q.mode = r - 10; }
            else if (r >= 2900) q.cents = (float) (r - 3000);
            else if (r >= 1900) q.semis = (float) (r - 2000);
            else if (r >= 1000) q.gain = (r - 1000) / 100.0f;
        });
    }
    void rename(int i) {
        auto* w = new juce::AlertWindow("Renombrar pad", "El nombre se muestra cuando el pad no tiene sample.", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor("n", pads[i].name); w->addButton("OK", 1);
        w->enterModalState(true, juce::ModalCallbackFunction::create([this, w, i](int ok) {
            if (ok) { const juce::ScopedLock l(lock); pads[i].name = w->getTextEditorContents("n"); } }), true);
    }
    void preset(bool save) {
        chooser = std::make_unique<juce::FileChooser>("Preset", juce::File(), "*.deejay");
        const int flags = juce::FileBrowserComponent::canSelectFiles | (save ? juce::FileBrowserComponent::saveMode
            | juce::FileBrowserComponent::warnAboutOverwriting : juce::FileBrowserComponent::openMode);
        chooser->launchAsync(flags, [this, save](const juce::FileChooser& c) {
            auto f = c.getResult(); if (f == juce::File()) return;
            if (save) {
                juce::XmlElement x("preset");
                x.setAttribute("vol", vol.getValue()); x.setAttribute("tone", tone.getValue()); x.setAttribute("fine", fine.getValue());
                for (int i = 0; i < STOP; ++i) {
                    auto& p = pads[i]; auto* e = x.createNewChildElement("pad");
                    e->setAttribute("i", i); e->setAttribute("name", p.name); e->setAttribute("file", p.file.getFullPathName());
                    e->setAttribute("mode", p.mode); e->setAttribute("mono", p.mono); e->setAttribute("gain", p.gain);
                    e->setAttribute("semis", p.semis); e->setAttribute("cents", p.cents);
                    e->setAttribute("start", p.start); e->setAttribute("end", p.end);
                }
                if (! x.writeTo(f.withFileExtension("deejay"))) error("No se pudo guardar.");
                return;
            }
            auto x = juce::parseXML(f);
            if (! x || ! x->hasTagName("preset")) return error(U("Preset no válido."));
            engine.push({2});
            vol.setValue(x->getDoubleAttribute("vol", 100)); tone.setValue(x->getDoubleAttribute("tone")); fine.setValue(x->getDoubleAttribute("fine"));
            for (auto* e : x->getChildIterator()) {
                const int i = e->getIntAttribute("i", -1); if (i < 0 || i >= STOP) continue;
                auto& p = pads[i]; auto path = e->getStringAttribute("file");
                { const juce::ScopedLock l(lock); p.s.reset(); p.file = juce::File(); }
                if (path.isNotEmpty()) load(i, juce::File(path));
                const juce::ScopedLock l(lock);
                p.name = e->getStringAttribute("name"); p.mode = e->getIntAttribute("mode"); p.mono = e->getBoolAttribute("mono", true);
                p.gain = (float) e->getDoubleAttribute("gain", 1); p.semis = (float) e->getDoubleAttribute("semis");
                p.cents = (float) e->getDoubleAttribute("cents");
                p.start = (float) e->getDoubleAttribute("start"); p.end = (float) e->getDoubleAttribute("end", 1);
            }
        });
    }
    void record(bool on) {
        { const juce::ScopedLock l(engine.recLock); engine.recorder = nullptr; }
        writer.reset();
        auto* d = dm.getCurrentAudioDevice();
        if (! on || ! d) return;
        auto f = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                     .getNonexistentChildFile("Deejaycito", ".wav");
        auto stream = f.createOutputStream(); if (! stream) return error("No se pudo grabar.");
        auto* w = juce::WavAudioFormat().createWriterFor(stream.get(), d->getCurrentSampleRate(), 2, 24, {}, 0);
        if (! w) return error("No se pudo grabar.");
        stream.release(); disk.startThread();
        writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(w, disk, 65536);
        const juce::ScopedLock l(engine.recLock); engine.recorder = writer.get();
    }
};
struct Scaler : juce::Component {   // keeps the 1691x930 design proportional at any window size
    Main main;
    Scaler() { addAndMakeVisible(main); }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff050a1c)); }
    void resized() override {
        const float s = juce::jmin(getWidth() / 1691.0f, getHeight() / 930.0f);
        main.setTransform(juce::AffineTransform::scale(s).translated((getWidth() - 1691 * s) / 2, (getHeight() - 930 * s) / 2));
    }
};
struct Window : juce::DocumentWindow {
    Window() : DocumentWindow(U("Audio Sample Trigger Pro – Baja Latencia"), juce::Colours::black, allButtons) {
        setUsingNativeTitleBar(true);
        auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea;
        auto* c = new Scaler();
        c->setSize(area.getWidth() * 8 / 10, area.getHeight() * 8 / 10);
        setContentOwned(c, true);
        setResizable(true, false); setResizeLimits(640, 360, 10000, 10000);
        centreWithSize(getWidth(), getHeight()); setVisible(true);
    }
    void closeButtonPressed() override { juce::JUCEApplication::quit(); }
};
struct App : juce::JUCEApplication {
    std::unique_ptr<Window> w;
    const juce::String getApplicationName() override { return "Deejaycito Sampler"; }
    const juce::String getApplicationVersion() override { return "0.1"; }
    void initialise(const juce::String&) override { w = std::make_unique<Window>(); }
    void shutdown() override { w.reset(); }
};
START_JUCE_APPLICATION(App)
