// FATZO - an emulated Ensoniq Fizmo for the MPC, by Corpsesoniq.
//
// The sound comes from the emulation core of Gizmo (zerosize-audio, MIT), which runs Ensoniq's own
// OS 1.10. The OS is not included: put the update zip in this plugin's Content/ROMs folder.
//
//   MPC notes/controllers -> emulated Fizmo -> Volume -> MPC
//
// Loading and booting happen on a worker thread. The audio thread only ever runs a machine that is ready.
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64   // 32-bit MPCs: list files on any drive
#endif
#include "mpc_plugin.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <mutex>
#include <thread>

extern "C" {
struct Fizmo;
Fizmo *fizmo_new(const uint8_t *, size_t, const uint8_t *, size_t, const uint8_t *, size_t);
void fizmo_button(Fizmo *, uint32_t, int);
int fizmo_saved(Fizmo *, uint8_t *);
struct PanelView { uint8_t digits[4], leds[32]; int16_t knobs[17], wave, sound, osc, preset; uint8_t name[17]; };   // as in engine/src/lib.rs
int fizmo_view(Fizmo *, PanelView *);
void fizmo_free(Fizmo *);
void fizmo_render(Fizmo *, float *, float *, size_t);
void fizmo_midi(Fizmo *, const uint8_t *, size_t);
void fizmo_knob(Fizmo *, uint32_t, uint32_t);
int fizmo_ready(Fizmo *);
int fizmo_preset(Fizmo *);
int fizmo_voices(Fizmo *);
int fizmo_dead(Fizmo *);
}

namespace {
// Order is permanent. Volume is first because the MPC nudges parameter 0 on every load.
enum { kKnobs = 17, kButtons = 34, kLamps = 26, kUser = 0x40000 };
enum { kVol, kPreset, kF, kI, kZ, kM, kO, kStatus, kCpu, kPeak, kVoices, kLate,
       kKnob0, kBtn0 = kKnob0 + kKnobs, kLamp0 = kBtn0 + kButtons, kDigit0 = kLamp0 + kLamps, kLine = kDigit0 + 4, kWave, kEdit, kNum };
enum { kLoading, kReady, kNoOs, kOverload };
const uint32_t kKnob[5] = {9, 13, 6, 5, 3};   // panel numbers of the F, I, Z, M, O knobs

// The other panel knobs: name, number on the panel's serial line, the values its two ends give, where the range starts.
struct Knob { const char *id, *name; uint32_t n; int lo, hi, start; };
const Knob KNOBS[kKnobs] = {
    {"tune", "Tune", 20, -24, 24, 0}, {"pitchamt", "Pitch Amt", 18, -127, 127, 0}, {"glide", "Glide Time", 19, 0, 99, 0},
    {"attack", "Attack", 17, 0, 99, 0}, {"decay", "Decay", 16, 0, 99, 0}, {"sustain", "Sustain", 12, 0, 127, 0}, {"release", "Release", 21, 0, 99, 0},
    {"level", "Level", 2, -30, 14, 0}, {"pan", "Pan", 1, -63, 63, 0}, {"wavesel", "Wave", 10, 1, 58, 0}, {"waveamt", "Wave Amt", 7, -127, 127, 0},
    {"cutoff", "Cutoff", 22, 0, 127, 0}, {"reso", "Resonance", 8, 0, 49, 0}, {"filtamt", "Filter Amt", 4, -127, 127, 0},
    {"speed", "Mod Speed", 0, 0, 99, 13}, {"mix", "FX Mix", 15, 0, 127, 0}, {"value", "Arp Value", 14, 0, 127, 0}};
int position(int k, int v)       // where the knob stands for this value, 0 to 127
{
    int lo = KNOBS[k].lo;
    if (v & 0x4000 && v > 0) { v &= 0x3fff; lo = 0; }      // the filter's envelope amount has no negative half
    return mpc::clamp(KNOBS[k].start + (int)std::lround((double)(v - lo) * (127 - KNOBS[k].start) / (KNOBS[k].hi - lo)), 0, 127);
}
const struct { const char *id, *name; uint8_t n; } BUTTONS[kButtons] = {
    {"b_s1", "Sound 1", 0x00}, {"b_s2", "Sound 2", 0x07}, {"b_s3", "Sound 3", 0x09}, {"b_s4", "Sound 4", 0x02}, {"b_o1", "Osc 1", 0x0F}, {"b_o2", "Osc 2", 0x0A},
    {"b_bank", "Bank", 0x19}, {"b_no", "- No", 0x0E}, {"b_yes", "+ Yes", 0x0D}, {"b_compare", "Compare", 0x20}, {"b_save", "Save", 0x0B},
    {"b_midi", "MIDI Edit", 0x08}, {"b_dump", "MIDI Dump", 0x0C}, {"b_fxbus", "Effect Bus", 0x13}, {"b_pitchmod", "Pitch Mod", 0x17},
    {"b_mono", "Mono", 0x1F}, {"b_env", "Env Select", 0x10}, {"b_envmode", "Env Mode", 0x18}, {"b_envvel", "Env Velocity", 0x1A},
    {"b_wavemod", "Wave Mod", 0x15}, {"b_filtenv", "Filter Env", 0x12}, {"b_filtmod", "Filter Mod", 0x11}, {"b_keys", "Filter Keys", 0x14},
    {"b_modsel", "Mod Select", 0x1C}, {"b_shape", "Mod Shape", 0x1B}, {"b_insert", "Insert", 0x04}, {"b_reverb", "Reverb", 0x01},
    {"b_varup", "Variation +", 0x1D}, {"b_vardn", "Variation -", 0x16}, {"b_tap", "Arp Tap", 0x1E}, {"b_arp", "Arp On", 0x05},
    {"b_arpkeys", "Arp Keyboard", 0x06}, {"b_arprange", "Arp Range", 0x03}, {"b_arpmode", "Arp Mode", 0x21}};
// Numbers of the lamps, in the order of the lamp parameters: Sound 1-4, Osc 1-2, Bank 1-2, Compare, Save, MIDI, Dump,
// Insert, Reverb, Arp On, Arp Keyboard, Envelope Pitch / Filter / Amp, Velocity, Filter Env, Filter Mod, Keys, Mono, LFO, Noise.
const uint8_t LAMPS[kLamps] = {11, 19, 3, 7, 6, 21, 4, 1, 22, 10, 20, 5, 0, 16, 26, 24, 17, 12, 14, 13, 27, 28, 8, 9, 15, 2};
const char *WAVES[59] = {"", "SAWTOOTH", "SQUARE WAVE", "FIZDRUMS", "LONG GONG 2", "CHIME-X", "MIRROR-X", "SPARKLERS", "TUBULAR-X", "BELL XWAVE 3", "BELL XWAVE 4", "MULTI BELL", "REZ LOOPS-2", "FAT SQUAREZ", "SAW REZ SWEEP", "TRANS BOY", "QUITE ODD", "STEPS REZ", "REZ SWEEP", "TINE XWAVE", "REZ POP ATAKS", "VOWELS", "SYLLABLES", "VODER-X", "TRANSWAVE AA", "TRANSWAVE AH", "TRANSWAVE EE", "TRANSWAVE OO", "HARMONIX", "BASS REZ 2", "CYBORG", "TRANS E.PIANO", "FRANKENWAVE", "TRANZGRUV 04", "LIGHT YEARS", "TRANZGRUV 05", "RAT BREATH X", "PULSEWAVEMOD", "SAMPLE & HOLD", "GREEN TRANCE", "YELLOW TRANCE", "COLOR WHEEL", "1K TEST SINE", "TRAN-REZ BASS", "ANA BS XWAVE", "TRANZGRUV 09", "TRANZGRUV 10", "STEPS", "CLAVINEX", "TRANZGRUV 02", "U B RANDOM", "STEP UP", "REZ SQUARE", "GET EVEN", "POLYMOD SWEEP", "ANALOG PAD X", "ORGAN XWAVE", "TRI SWEEP", "BRAINIAC"};
thread_local bool tSelf = false;                 // this thread is writing the plugin's own display

double threadTime() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

mpc::PluginInfo makeInfo()
{
    mpc::PluginInfo i;
    i.name = "FATZO"; i.vendor = "Corpsesoniq"; i.uniqueId = MPC_FOURCC('C','f','t','z'); i.version = 1000;
    i.isInstrument = true; i.numInputs = 0; i.numOutputs = 2;
    return i;
}

std::atomic<int> gWorkerStage{0}, gAudioStage{0}, gBlocks{0};
mpc::Param readout(mpc::Param p) { return p; }
}

class Fatzo : public mpc::Plugin
{
public:
    Fatzo() : mpc::Plugin(makeInfo())
    {
        addParam(mpc::floatParam("volume", "Volume", -40.0f, 24.0f, 6.0f, "dB", 1));
        addParam(mpc::choiceParam("preset", "Preset", {
        "01 MovieLife Pad", "02 DelArpLayers", "03 Bass&Lead", "04 DK Pad",
        "05 Phasestep VelSwt", "06 AnaStrng Pad", "07 Eden Pad", "08 Gargantuan",
        "09 Percolator Splt", "10 ChimeHorn+", "11 Trigger Split", "12 Belly Bass",
        "13 MultiBass 1", "14 Chainsaw Lead", "15 Phiz Zplit", "16 Sand Storm",
        "17 RhythmPad Split", "18 Sharp Pad", "19 Arp Percs", "20 TwinkleArp",
        "21 EP Pad", "22 RandomArps", "23 4 Leads", "24 CC Rhythm Lead",
        "25 SH's", "26 PhizClavZplit", "27 Saturn Dance Spl", "28 HornFrogg Stab",
        "29 String Bass Splt", "30 Bell Bass Splt", "31 Dance Selects", "32 Glappin VelSwtch",
        "33 Ray's Interupt", "34 AtomicSplashDown", "35 Big Pad", "36 Bellzigger",
        "37 4 Pads 3", "38 Motion Pad", "39 Rez O'Pad", "40 AnaArpSelects",
        "41 Arp Layer", "42 ArpSplit", "43 HiPass Arps", "44 Arp Pad 1",
        "45 OutThereSplit", "46 NorthHunting Pad", "47 HornPulsa Pad", "48 Lead Me To It",
        "49 I.O.U. etc.", "50 Trance/BellSplit", "51 YesZap Stab", "52 Rich Vel Splt",
        "53 Sand Soft Pad", "54 Crystal Split", "55 QMe Noise", "56 Jim's Interupt",
        "57 Organs", "58 4 Analogs", "59 Trans Puls Splt", "60 CozmicPad",
        "61 Warp Bass", "62 Vocoder Grv", "63 Drum Fun", "64 Template Preset"}, 0));
        // The five Fizmo knobs. 0 is the middle, where a preset sounds as it was stored.
        addParam(mpc::intParam("f", "Realtime 1", -64, 63, 0)); addParam(mpc::intParam("i", "Realtime 2", -64, 63, 0));
        addParam(mpc::intParam("z", "Realtime 3", -64, 63, 0)); addParam(mpc::intParam("m", "Realtime 4", -64, 63, 0));
        addParam(mpc::intParam("o", "Realtime 5", -64, 63, 0));
        // Readouts, written by the plugin.
        addParam(readout(mpc::choiceParam("status", "Status", {"Loading", "Ready", "No OS", "Too slow"}, kLoading)));
        addParam(readout(mpc::intParam("cpu", "CPU", 0, 200, 0, "%")));
        addParam(readout(mpc::intParam("peak", "Worst Block", 0, 200, 0, "%")));
        addParam(readout(mpc::intParam("voices", "Voices", 0, 48, 0)));
        addParam(readout(mpc::intParam("late", "Late Blocks", 0, 9999, 0)));
        for (const Knob &k : KNOBS) addParam(mpc::intParam(k.id, k.name, 0, 127, 64));
        for (auto &b : BUTTONS) addParam(mpc::boolParam(b.id, b.name, false));
        char id[8], nm[16];
        for (int i = 0; i < kLamps; i++) { std::snprintf(id, 8, "l%d", i); std::snprintf(nm, 16, "Lamp %d", i + 1); addParam(mpc::intParam(id, nm, 0, 1, 0)); }
        for (int i = 0; i < 4; i++) { std::snprintf(id, 8, "d%d", i); std::snprintf(nm, 16, "Digit %d", i + 1); addParam(mpc::intParam(id, nm, 0, 127, 0)); }
        addParam(mpc::intParam("line", "Preset Name", 0, 199, kLineLoading));
        addParam(mpc::intParam("wavename", "Wave Name", 0, 58, 0));
        addParam(mpc::intParam("edit", "Editing", 0, 8, 8));
        for (float &f : last_) f = -1e9f;
        for (auto &n : names_) n = "";
        ::mkdir(mpc::contentPath("Log").c_str(), 0777);
        note("--- FATZO 1.0.0, %d bit: created", (int)sizeof(void *) * 8);
        worker_ = std::thread([this] { work(); });
    }
    ~Fatzo() override
    {
        quit_ = true;
        if (worker_.joinable()) worker_.join();
        fizmo_free(m_.load());
        note("removed");
    }

    void parameterChanged(int i, float v) override
    {
        if (i >= kF && i <= kO) turned_.fetch_or(1u << (i - kF));
        if (tSelf || i < kKnob0 || i >= kLamp0) return;
        if (i < kBtn0) {
            const int k = i - kKnob0, p = (int)std::lround(v);
            if (at_[k].exchange(p) == p) return;                     // the MPC repeating what the plugin showed
            touched_[k] = ticks_.load(); knobs_.fetch_or(1u << k);
        } else if (v >= 0.5f) pressed_.fetch_or(1ull << (i - kBtn0));
    }
    bool formatValue(int i, float v, std::string &out) override
    {
        const int n = (int)std::lround(v);
        if (i == kLine) {
            if (n == kLineLoading) out = "STARTING...";
            else if (n == kLineNoOs) out = "ADD THE OS ZIP";
            else if (n == kLineSlow) out = "TOO SLOW";
            else { std::lock_guard<std::mutex> g(namesMx_); out = names_[(n % 64)]; if (out.empty()) out = param(kPreset).choices[(size_t)(n % 64)].substr(3); }
            return true;
        }
        if (i == kWave) { out = WAVES[mpc::clamp(n, 0, 58)]; return true; }
        if (i == kEdit) { char t[24] = ""; if (n < 8) std::snprintf(t, 24, "SOUND %d  OSC %d", n / 2 + 1, n % 2 + 1); out = t; return true; }
        if (i >= kKnob0 && i < kBtn0) {
            const Knob &k = KNOBS[i - kKnob0]; const int lo = i - kKnob0 == 13 && filterEnv_ ? 0 : k.lo;
            const int x = (int)std::lround(lo + (double)(std::max(n, k.start) - k.start) * (k.hi - lo) / (127 - k.start));
            char t[16]; std::snprintf(t, 16, k.lo < 0 && lo < 0 ? "%+d" : "%d", x); out = t; return true;
        }
        return false;
    }
    // After the parameters of a project: the edit knobs only mirrored the preset, so they must not change it now.
    void saveExtraState(std::vector<uint8_t> &out) override { out.push_back(1); }
    void loadExtraState(const uint8_t *, size_t) override { knobs_ = 0; pressed_ = 0; armed_ = 0; refresh_ = true; }
    void reset() override { silence_ = true; }

    void process(mpc::ProcessContext &c) override
    {
        const int n = c.numFrames;
        float *L = c.outputs[0], *R = c.outputs[1];
        Fizmo *m = m_.load(std::memory_order_acquire);
        gBlocks.fetch_add(1, std::memory_order_relaxed);
        if (!policyKnown_) { sched_param sp{}; int pol = 0; pthread_getschedparam(pthread_self(), &pol, &sp); rPolicy_ = pol * 1000 + sp.sched_priority; policyKnown_ = true; }
        if (!m || stopped_) return;                       // still loading: the framework has cleared the outputs
        const double t0 = threadTime();

        if (silence_.exchange(false))
            for (uint8_t cc : {64, 120, 123}) { const uint8_t b[3] = {0xB0, cc, 0}; fizmo_midi(m, b, 3); }

        // The OS needs up to half a second to load a preset with its effect. Ask only when it can take one,
        // so scrolling through the list lands on the last one chosen.
        if (hold_ > 0) hold_ -= n;
        ticks_.fetch_add(n);
        panel(m, n);
        const int want = getInt(kPreset);
        if (want != sent_ && hold_ <= 0 && fizmo_ready(m)) {
            const uint8_t b[2] = {0xC0, (uint8_t)want}; fizmo_midi(m, b, 2);
            sent_ = want; hold_ = 13230;
        } else if (want == sent_ && hold_ <= 0 && fizmo_preset(m) != sent_) {      // chosen with the panel's own buttons
            sent_ = fizmo_preset(m); tSelf = true; set(kPreset, (float)sent_); tSelf = false; presetMoved_ = true;
        }
        const unsigned turned = turned_.exchange(0);
        for (int k = 0; k < 5; k++)
            if (turned >> k & 1) fizmo_knob(m, kKnob[k], (uint32_t)std::min(1023, 512 + 8 * getInt(kF + k) + (getInt(kF + k) == 63 ? 7 : 0)));

        int at = 0, e = 0; bool cut = false;
        while (at < n) {
            while (e < c.numMidiEvents && c.midi[e].sampleOffset <= at) midi(m, c.midi[e++]);
            int len = std::min(32, n - at);
            if (e < c.numMidiEvents) len = std::min(len, c.midi[e].sampleOffset - at);
            gAudioStage = 2;
            fizmo_render(m, L + at, R + at, (size_t)len);
            gAudioStage = 1;
            at += len;
            // Never hold up the MPC: give up on this block before its time is over, and altogether if that goes on.
            if (at < n && threadTime() - t0 > 0.85 * n / c.sampleRate) { cut = guard_; if (cut) break; }
        }
        while (e < c.numMidiEvents) midi(m, c.midi[e++]);

        const float target = std::pow(10.0f, get(kVol) / 20.0f), step = (target - gain_) / n;
        for (int i = 0; i < n; i++) { gain_ += step; L[i] = mpc::clamp(L[i] * gain_, -1.0f, 1.0f); R[i] = mpc::clamp(R[i] * gain_, -1.0f, 1.0f); }
        gain_ = target;

        // The reading: this thread's own CPU time against the time the block lasts.
        const double used = threadTime() - t0, length = n / c.sampleRate, pc = 100.0 * used / length;
        sumUsed_ += used; sumLen_ += length; worst_ = std::max(worst_, pc);
        if (cut || pc > 100.0) { late_++; trouble_ += 4; } else if (trouble_ > 0) trouble_--;
        if (guard_ && trouble_ > 400) stopped_ = true;
        if (sumLen_ >= 0.5 || stopped_) {
            rCpu_ = (int)std::lround(100.0 * sumUsed_ / sumLen_); rPeak_ = (int)std::lround(worst_);
            rVoices_ = fizmo_voices(m); rLate_ = late_; rFrames_ = n; rPreset_ = fizmo_preset(m); rDead_ = fizmo_dead(m);
            reading_.fetch_add(1, std::memory_order_release);
            sumUsed_ = sumLen_ = worst_ = 0;
        }
    }

private:
    enum { kLineLoading = 190, kLineNoOs = 191, kLineSlow = 192 };

    // Buttons and edit knobs to the machine, and a look at its panel about 30 times a second.
    void panel(Fizmo *m, int n)
    {
        const unsigned k = armed_.exchange(knobs_.exchange(0));      // one block later, so that loading a project can call them off
        for (int i = 0; i < kKnobs; i++) if (k >> i & 1) { const int p = at_[i]; fizmo_knob(m, KNOBS[i].n, (uint32_t)std::min(1023, p * 8 + p / 18)); }
        const uint64_t b = pressed_.exchange(0);
        for (int i = 0; i < kButtons; i++) {
            if (b >> i & 1 && down_[i] == 0) { fizmo_button(m, BUTTONS[i].n, 1); down_[i] = 3528; }
            else if (down_[i] > 0 && (down_[i] -= n) <= 0) { down_[i] = 0; fizmo_button(m, BUTTONS[i].n, 0); letGo_.fetch_or(1ull << i); }
        }
        if ((look_ -= n) > 0 || viewReady_.load(std::memory_order_acquire)) return;
        look_ = 1470;
        if (!savedReady_.load(std::memory_order_acquire) && fizmo_saved(m, saved_.data())) savedReady_.store(true, std::memory_order_release);
        if (fizmo_view(m, &view_)) viewReady_.store(true, std::memory_order_release);
    }

    // Everything goes to the Fizmo's first channel, whatever channel the track uses. Program changes are left out:
    // the Preset control decides.
    static void midi(Fizmo *m, const mpc::MidiEvent &e)
    {
        if (e.data[0] < 0x80 || e.data[0] >= 0xF0 || e.isProgramChange()) return;
        const uint8_t b[3] = {e.status(), e.data[1], e.data[2]};
        fizmo_midi(m, b, e.size);
    }

    // ---- worker thread: files, booting, screen updates, log ------------------------------------------------------
    void show(int i, int v, bool force = false)
    {
        v = mpc::clamp(v, (int)param(i).min, (int)param(i).max);
        if (last_[i] == (float)v && !force) return;
        last_[i] = (float)v; tSelf = true; set(i, (float)v); tSelf = false; notifyHostParameterChanged(i);
    }
    void screen()
    {
        if (refresh_.exchange(false)) for (int i = kStatus; i < kNum; i++) last_[i] = -1e9f;
        // A button has to be let go here as well: the MPC keeps its own copy, and only a tap from 0 to 1 reaches the plugin.
        const uint64_t up = letGo_.exchange(0);
        for (int i = 0; i < kButtons; i++) if (up >> i & 1) show(kBtn0 + i, 0, true);
        if (presetMoved_.exchange(false)) notifyHostParameterChanged(kPreset);
        if (++beat_ % 7 == 0) blink_ = !blink_;
        if (viewReady_.load(std::memory_order_acquire)) {
            const PanelView v = view_; viewReady_.store(false, std::memory_order_release);
            std::memcpy(leds_, v.leds, sizeof leds_); seen_ = true; filterEnv_ = (v.knobs[13] & 0x4000) && v.knobs[13] > 0;
            const int64_t now = ticks_.load();
            for (int k = 0; k < kKnobs - 1; k++) {
                if (now - touched_[k] < 26460) continue;             // a hand is on it: the plugin does not pull back
                const int p = position(k, v.knobs[k]);
                at_[k] = p; show(kKnob0 + k, p);
            }
            for (int i = 0; i < 4; i++) show(kDigit0 + i, v.digits[i] & 127);
            show(kWave, v.wave); show(kEdit, v.sound * 2 + v.osc);
            const std::string name((const char *)v.name); bool fresh = false;
            { std::lock_guard<std::mutex> g(namesMx_); if (names_[v.preset & 63] != name) { names_[v.preset & 63] = name; fresh = true; } }
            if (fresh) flip_ = !flip_;                               // a new number makes the MPC read the text again
            line_ = (v.preset & 63) + (flip_ ? 64 : 0);
        }
        show(kLine, stopped_ ? (int)kLineSlow : m_.load() ? line_ : noOs_ ? (int)kLineNoOs : (int)kLineLoading);
        if (seen_) for (int i = 0; i < kLamps; i++) { const int l = leds_[LAMPS[i]]; show(kLamp0 + i, l == 1 || (l == 2 && blink_)); }
        if (savedReady_.load(std::memory_order_acquire)) {
            ::mkdir(mpc::contentPath("Saved").c_str(), 0777);
            const std::string to = mpc::contentPath("Saved/saved-presets.bin"), tmp = to + ".new"; bool ok = false;
            if (FILE *f = std::fopen(tmp.c_str(), "wb")) { ok = std::fwrite(saved_.data(), 1, kUser, f) == kUser; ok = std::fflush(f) == 0 && ok; fsync(fileno(f)); std::fclose(f); }
            ok = ok && std::rename(tmp.c_str(), to.c_str()) == 0;
            note(ok ? "saved the preset memory" : "could not write saved-presets.bin");
            savedReady_.store(false, std::memory_order_release);
        }
    }
    void note(const char *fmt, ...)
    {
        if (FILE *f = std::fopen(mpc::contentPath("Log/fatzo-log.txt").c_str(), "a")) {
            va_list a; va_start(a, fmt); std::vfprintf(f, fmt, a); va_end(a); std::fputc('\n', f); std::fflush(f); fsync(fileno(f)); std::fclose(f);
        }
    }
    bool load()
    {
        std::vector<uint8_t> rom;
        gWorkerStage = 2; std::vector<uint8_t> user; if (!mpc::readFile(mpc::contentPath("Saved/saved-presets.bin"), user)) mpc::readFile(mpc::contentPath("saved-presets.bin"), user);   // test builds kept it one folder up if (user.size() != kUser) user.clear();
        if (!mpc::readFile(mpc::contentPath("gizmo-wave-rom.bin"), rom)) { note("gizmo-wave-rom.bin is missing"); return false; }
        std::vector<std::string> files;
        const std::string dir = mpc::contentPath("ROMs");
        if (DIR *d = ::opendir(dir.c_str())) {
            while (dirent *e = ::readdir(d)) if (e->d_name[0] != '.') files.push_back(e->d_name);
            ::closedir(d);
        }
        std::sort(files.begin(), files.end());
        for (const std::string &f : files) {
            if (quit_) return false;
            struct stat st;
            const std::string path = dir + "/" + f;
            if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (8 << 20)) continue;
            std::vector<uint8_t> b;
            if (!mpc::readFile(path, b) || b.empty()) continue;
            const auto t = std::chrono::steady_clock::now();
            note("booting %s", f.c_str()); gWorkerStage = 3;
            if (Fizmo *m = fizmo_new(b.data(), b.size(), rom.data(), rom.size(), user.data(), user.size())) {
                note("booted from %s in %.1f s", f.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
                for (int k = 0; k < 5; k++) if (getInt(kF + k) != 0) turned_.fetch_or(1u << k);
                gWorkerStage = 4;
                m_.store(m, std::memory_order_release);
                return true;
            }
        }
        return false;
    }
    // What this thread started as, and what the machine is. Then steps back behind everything the MPC does.
    void system()
    {
        sched_param sp{}; int pol = 0; pthread_getschedparam(pthread_self(), &pol, &sp);
        rlimit rt{}, st{}; getrlimit(RLIMIT_RTTIME, &rt); getrlimit(RLIMIT_STACK, &st);
        note("worker started as policy %d priority %d, rttime %lld, stack %lld, cores %ld, page %ld", pol, sp.sched_priority,
             (long long)rt.rlim_cur, (long long)st.rlim_cur, sysconf(_SC_NPROCESSORS_ONLN), sysconf(_SC_PAGESIZE));
        if (FILE *f = std::fopen("/proc/cpuinfo", "r")) { char l[400]; std::string parts;
            while (std::fgets(l, sizeof l, f)) if (!std::strncmp(l, "CPU part", 8)) { l[std::strcspn(l, "\n")] = 0; parts += std::strrchr(l, ' ') ? std::strrchr(l, ' ') : ""; }
            std::fclose(f); note("cpu parts%s", parts.c_str()); }
        sp.sched_priority = 0; pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    }
    void work()
    {
        for (int i = 0; i < 10 && !quit_; i++) nap();     // let the MPC finish restoring the project first
        if (quit_) return;
        gWorkerStage = 1; system();
        int seen = 0, tick = 0; bool said = false;
        while (!quit_) {
            if (!m_.load() && tick++ % 80 == 0) {         // looks again every two seconds until the OS is there
                if (!said) show(kStatus, kLoading);
                const bool ok = load();
                show(kStatus, ok ? kReady : kNoOs); noOs_ = !ok;
                if (!ok && !said) { note("no Fizmo OS file in Content/ROMs"); said = true; }
            }
            const int r = reading_.load(std::memory_order_acquire);
            if (r != seen) {
                seen = r;
                show(kStatus, stopped_ ? kOverload : kReady);
                if (r == 1) note("audio thread policy %d priority %d", rPolicy_ / 1000, rPolicy_ % 1000);
                if (stopped_) note("stopped: too slow. cpu %d%%  worst %d%%  voices %d  late %d  block %d", (int)rCpu_, (int)rPeak_, (int)rVoices_, (int)rLate_, (int)rFrames_);
                show(kCpu, rCpu_); show(kPeak, rPeak_); show(kVoices, rVoices_); show(kLate, rLate_);
                if (r % 4 == 0 && (r < 9 || rVoices_ > 0))
                    note("preset %02d  cpu %d%%  worst %d%%  voices %d  late %d  block %d%s", rPreset_ + 1, (int)rCpu_, (int)rPeak_, (int)rVoices_, (int)rLate_, (int)rFrames_, rDead_ ? "  ENGINE STOPPED" : "");
            }
            screen();
            nap();
        }
    }
    static void nap() { std::this_thread::sleep_for(std::chrono::milliseconds(25)); }

    const bool guard_ = std::getenv("FIZMO_NO_GUARD") == nullptr;   // for tests in slow simulators
    std::atomic<Fizmo *> m_{nullptr};
    std::atomic<bool> quit_{false}, silence_{false}, stopped_{false};
    std::atomic<unsigned> turned_{0};
    std::atomic<int> reading_{0}, rCpu_{0}, rPeak_{0}, rVoices_{0}, rLate_{0}, rFrames_{0}, rPreset_{0}, rDead_{0}, rPolicy_{0};
    std::atomic<int> at_[kKnobs] = {}; std::atomic<int64_t> touched_[kKnobs] = {}, ticks_{100000};
    std::atomic<unsigned> knobs_{0}, armed_{0}; std::atomic<uint64_t> pressed_{0}, letGo_{0};
    std::atomic<bool> viewReady_{false}, savedReady_{false}, refresh_{false}, presetMoved_{false}, filterEnv_{false};
    PanelView view_{}; std::vector<uint8_t> saved_ = std::vector<uint8_t>(kUser);
    int down_[kButtons] = {}, look_ = 0;                  // audio thread
    uint8_t leds_[32] = {}; float last_[kNum]; int line_ = 0, beat_ = 0; bool blink_ = false, seen_ = false, flip_ = false, noOs_ = false;   // worker
    std::mutex namesMx_; std::string names_[64];
    int sent_ = 0, hold_ = 0, late_ = 0, trouble_ = 0; bool policyKnown_ = false;                  // the OS boots on preset 1
    float gain_ = 2.0f;
    double sumUsed_ = 0, sumLen_ = 0, worst_ = 0;
    std::thread worker_;
};

MPC_PLUGIN_ENTRY(Fatzo)
