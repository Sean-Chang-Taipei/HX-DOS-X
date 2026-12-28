// Offline CM-32L / MT-32 ROM -> Gravis Ultrasound GF1PATCH110 (.PAT + MT32.CFG) Baker
// Uses libmt32emu (munt) externally. Never commit ROMs or generated .PAT files.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <mt32emu/mt32emu.h>

namespace fs = std::filesystem;

#pragma pack(push, 1)
struct PatHeader {
    char     header[12];       // "GF1PATCH110\0"
    char     gravis_id[10];    // "ID#000002\0"
    char     description[60];
    uint8_t  instruments;
    int8_t   voices;
    int8_t   channels;
    uint16_t wave_forms;
    uint16_t master_volume;
    uint32_t data_size;
    char     reserved[36];
};
static_assert(sizeof(PatHeader) == 129, "PatHeader must be 129 bytes");

struct PatInstrument {
    uint16_t instrument;
    char     instrument_name[16];
    int32_t  instrument_size;
    int8_t   layers;
    char     reserved[40];
};
static_assert(sizeof(PatInstrument) == 63, "PatInstrument must be 63 bytes");

struct PatLayer {
    int8_t  layer_duplicate;
    int8_t  layer;
    int32_t layer_size;
    int8_t  samples;
    char    reserved[40];
};
static_assert(sizeof(PatLayer) == 47, "PatLayer must be 47 bytes");

struct PatSample {
    char     wave_name[7];
    uint8_t  fractions;
    int32_t  wave_size;
    int32_t  start_loop;
    int32_t  end_loop;
    uint16_t sample_rate;
    int32_t  low_frequency;
    int32_t  high_frequency;
    int32_t  root_frequency;
    int16_t  tune;
    uint8_t  balance;
    uint8_t  envelope_rate[6];
    uint8_t  envelope_offset[6];
    uint8_t  tremolo_sweep;
    uint8_t  tremolo_rate;
    uint8_t  tremolo_depth;
    uint8_t  vibrato_sweep;
    uint8_t  vibrato_rate;
    uint8_t  vibrato_depth;
    uint8_t  modes;
    int16_t  scale_frequency;
    uint16_t scale_factor;
    char     reserved[36];
};
static_assert(sizeof(PatSample) == 96, "PatSample must be 96 bytes");
#pragma pack(pop)

// Exact 128-entry equal-temperament MIDI note frequencies in milliHertz (A4 = 440000)
static const uint32_t kMidiNoteMhz[128] = {
       8176u,    8662u,    9177u,    9723u,   10301u,   10913u,   11562u,   12250u,
      12978u,   13750u,   14568u,   15434u,   16352u,   17324u,   18354u,   19445u,
      20602u,   21827u,   23125u,   24500u,   25957u,   27500u,   29135u,   30868u,
      32703u,   34648u,   36708u,   38891u,   41203u,   43654u,   46249u,   48999u,
      51913u,   55000u,   58270u,   61735u,   65406u,   69296u,   73416u,   77782u,
      82407u,   87307u,   92499u,   97999u,  103826u,  110000u,  116541u,  123471u,
     130813u,  138591u,  146832u,  155563u,  164814u,  174614u,  184997u,  195998u,
     207652u,  220000u,  233082u,  246942u,  261626u,  277183u,  293665u,  311127u,
     329628u,  349228u,  369994u,  391995u,  415305u,  440000u,  466164u,  493883u,
     523251u,  554365u,  587330u,  622254u,  659255u,  698456u,  739989u,  783991u,
     830609u,  880000u,  932328u,  987767u, 1046502u, 1108731u, 1174659u, 1244508u,
    1318510u, 1396913u, 1479978u, 1567982u, 1661219u, 1760000u, 1864655u, 1975533u,
    2093005u, 2217461u, 2349318u, 2489016u, 2637020u, 2793826u, 2959955u, 3135963u,
    3322438u, 3520000u, 3729310u, 3951066u, 4186009u, 4434922u, 4698636u, 4978032u,
    5274041u, 5587652u, 5919911u, 6271927u, 6644875u, 7040000u, 7458620u, 7902133u,
    8372018u, 8869844u, 9397273u, 9956063u,10548082u,11175303u,11839822u,12543854u
};

// Keep every baked wave <= 16300 samples (32600 bytes) so 512 KB GUS MAX
// loads them at full 16-bit precision without triggering downconversion.
static constexpr size_t kMaxSamples = 16300;
static constexpr uint32_t kMelodicRender = 35200; // 1.10 s @ 32000 Hz
static constexpr uint32_t kDrumRender    = 24000; // 0.75 s @ 32000 Hz

static void sendResetAndFlush(MT32Emu::Synth &synth) {
    // Roland MT-32 DT1: All Parameters Reset (7F 00 00)
    static const MT32Emu::Bit8u kResetSysex[] = {
        0xF0, 0x41, 0x10, 0x16, 0x12, 0x7F, 0x00, 0x00, 0x01, 0xF7
    };
    synth.playSysex(kResetSysex, sizeof(kResetSysex));
    synth.flushMIDIQueue();
    // Drain any residual voices
    std::vector<int16_t> drain(512 * 2, 0);
    synth.render(drain.data(), 512);
}

static std::vector<int16_t> renderMono(MT32Emu::Synth &synth, uint32_t frames) {
    std::vector<int16_t> stereo(frames * 2, 0);
    synth.render(stereo.data(), frames);
    std::vector<int16_t> mono(frames, 0);
    for (uint32_t i = 0; i < frames; ++i) {
        int32_t m = (static_cast<int32_t>(stereo[i * 2]) +
                     static_cast<int32_t>(stereo[i * 2 + 1])) / 2;
        mono[i] = static_cast<int16_t>(m);
    }
    return mono;
}

static void trimLeading(std::vector<int16_t> &pcm, size_t maxTrim = 1024) {
    size_t start = 0;
    size_t limit = std::min(maxTrim, pcm.size());
    while (start < limit && std::abs(static_cast<int>(pcm[start])) <= 8) {
        ++start;
    }
    if (start > 0) {
        pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(start));
    }
}

static int16_t findPeak(const std::vector<int16_t> &pcm) {
    int32_t pk = 0;
    for (int16_t s : pcm) {
        int32_t a = std::abs(static_cast<int>(s));
        if (a > pk) pk = a;
    }
    return static_cast<int16_t>(std::min<int32_t>(pk, 32767));
}

static void normalizePeak(std::vector<int16_t> &pcm, int32_t target = 28000) {
    int32_t pk = findPeak(pcm);
    if (pk < 64) return;
    double scale = static_cast<double>(target) / static_cast<double>(pk);
    for (int16_t &s : pcm) {
        int32_t v = static_cast<int32_t>(std::lround(static_cast<double>(s) * scale));
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        s = static_cast<int16_t>(v);
    }
}

static double regionRms(const std::vector<int16_t> &pcm, size_t a, size_t b) {
    if (a >= pcm.size() || b <= a) return 0.0;
    b = std::min(b, pcm.size());
    double sum = 0.0;
    for (size_t i = a; i < b; ++i) {
        double v = static_cast<double>(pcm[i]);
        sum += v * v;
    }
    return std::sqrt(sum / static_cast<double>(b - a));
}

static void trimTrailing(std::vector<int16_t> &pcm, int16_t thresh = 64, size_t minLen = 2048) {
    size_t end = pcm.size();
    while (end > minLen && std::abs(static_cast<int>(pcm[end - 1])) <= thresh) {
        --end;
    }
    if (end < pcm.size()) {
        pcm.resize(end);
    }
}

static bool findSeamlessLoop(const std::vector<int16_t> &pcm,
                             size_t &outStart,
                             size_t &outEnd) {
    const size_t minStart = 6400; // preserve ~200 ms LA-32 attack transient
    const size_t maxEnd   = std::min(pcm.size(), kMaxSamples);
    const size_t minLoop  = 4000;
    const size_t maxLoop  = 9600;
    if (maxEnd <= minStart + minLoop + 64) {
        return false;
    }

    // Collect positive-going zero crossings in [minStart, maxEnd - 32]
    std::vector<size_t> zc;
    for (size_t i = minStart; i + 32 < maxEnd; ++i) {
        if (pcm[i] <= 0 && pcm[i + 1] > 0) {
            zc.push_back(i + 1);
        }
    }
    if (zc.size() < 2) {
        return false;
    }

    double bestErr = 1e30;
    size_t bestS = 0;
    size_t bestE = 0;
    const size_t win = 16;

    for (size_t a = 0; a < zc.size(); ++a) {
        size_t s = zc[a];
        if (s + minLoop >= maxEnd) break;
        // Limit candidate start scan to stay fast while covering many cycles
        if (s > minStart + 1800) break;

        for (size_t b = a + 1; b < zc.size(); ++b) {
            size_t e = zc[b];
            size_t len = e - s;
            if (len < minLoop) continue;
            if (len > maxLoop || e >= maxEnd) break;

            double err = 0.0;
            for (size_t k = 0; k < win; ++k) {
                double d = static_cast<double>(pcm[s + k]) - static_cast<double>(pcm[e + k]);
                err += d * d;
                if (err >= bestErr) break;
            }
            if (err < bestErr) {
                bestErr = err;
                bestS = s;
                bestE = e;
            }
        }
    }

    if (bestE <= bestS + minLoop) {
        return false;
    }
    outStart = bestS;
    outEnd   = bestE;
    return true;
}

static bool writePatFile(const fs::path &path,
                         const std::string &instName,
                         const std::vector<int16_t> &pcm,
                         uint16_t sampleRate,
                         uint32_t rootFreqMhz,
                         bool looped,
                         size_t loopStart,
                         size_t loopEnd) {
    uint32_t waveBytes = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    uint32_t layerDataSize = static_cast<uint32_t>(sizeof(PatSample)) + waveBytes;
    uint32_t instDataSize  = static_cast<uint32_t>(sizeof(PatLayer)) + layerDataSize;

    PatHeader hdr{};
    std::memcpy(hdr.header, "GF1PATCH110", 11);
    std::memcpy(hdr.gravis_id, "ID#000002", 9);
    std::snprintf(hdr.description, sizeof(hdr.description), "HX-DOS-X CM-32L Baked: %s", instName.c_str());
    hdr.instruments   = 1;
    hdr.voices        = 14;
    hdr.channels      = 0;
    hdr.wave_forms    = 1;
    hdr.master_volume = 127;
    hdr.data_size     = waveBytes;

    PatInstrument inst{};
    inst.instrument = 0;
    std::strncpy(inst.instrument_name, instName.c_str(), sizeof(inst.instrument_name) - 1);
    inst.instrument_size = static_cast<int32_t>(instDataSize);
    inst.layers = 1;

    PatLayer layer{};
    layer.layer_duplicate = 0;
    layer.layer = 0;
    layer.layer_size = static_cast<int32_t>(layerDataSize);
    layer.samples = 1;

    PatSample smp{};
    std::memcpy(smp.wave_name, instName.c_str(), std::min<size_t>(instName.size(), sizeof(smp.wave_name) - 1));
    smp.fractions      = 0;
    smp.wave_size      = static_cast<int32_t>(waveBytes);
    smp.start_loop     = static_cast<int32_t>((looped ? loopStart : 0) * sizeof(int16_t));
    smp.end_loop       = static_cast<int32_t>((looped ? loopEnd : pcm.size()) * sizeof(int16_t));
    smp.sample_rate    = sampleRate;
    smp.low_frequency  = 0;
    smp.high_frequency = 20000000;
    smp.root_frequency = static_cast<int32_t>(rootFreqMhz);
    smp.tune           = 1;
    smp.balance        = 7;
    for (int i = 0; i < 6; ++i) {
        smp.envelope_rate[i]   = 63;
        smp.envelope_offset[i] = 240;
    }
    smp.modes           = looped ? 0x05u : 0x01u; // 16-bit signed (+ loop enable)
    smp.scale_frequency = 60;
    smp.scale_factor    = 1024;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    ofs.write(reinterpret_cast<const char *>(&inst), sizeof(inst));
    ofs.write(reinterpret_cast<const char *>(&layer), sizeof(layer));
    ofs.write(reinterpret_cast<const char *>(&smp), sizeof(smp));
    ofs.write(reinterpret_cast<const char *>(pcm.data()), static_cast<std::streamsize>(waveBytes));
    return ofs.good();
}

static uint8_t rootNoteForProgram(int prog) {
    if (prog >= 32 && prog <= 47) return 48; // C3 for Bass
    if (prog >= 72 && prog <= 87) return 72; // C5 for Pipe / Lead
    return 60;                               // C4 default
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: %s <rom_dir> <out_dir>\n", argv[0]);
        return 1;
    }
    fs::path romDir = argv[1];
    fs::path outDir = argv[2];
    fs::create_directories(outDir);

    fs::path ctrlPath = romDir / "CM32L_CONTROL.ROM";
    fs::path pcmPath  = romDir / "CM32L_PCM.ROM";

    MT32Emu::FileStream ctrlFile;
    MT32Emu::FileStream pcmFile;
    if (!ctrlFile.open(ctrlPath.c_str())) {
        std::fprintf(stderr, "ERROR: cannot open %s\n", ctrlPath.c_str());
        return 1;
    }
    if (!pcmFile.open(pcmPath.c_str())) {
        std::fprintf(stderr, "ERROR: cannot open %s\n", pcmPath.c_str());
        return 1;
    }

    const MT32Emu::ROMImage *ctrlImg = MT32Emu::ROMImage::makeROMImage(&ctrlFile);
    const MT32Emu::ROMImage *pcmImg  = MT32Emu::ROMImage::makeROMImage(&pcmFile);
    if (!ctrlImg || !pcmImg) {
        std::fprintf(stderr, "ERROR: failed creating ROMImage objects\n");
        return 1;
    }

    MT32Emu::Synth synth;
    if (!synth.open(*ctrlImg, *pcmImg, 32, MT32Emu::AnalogOutputMode_COARSE)) {
        std::fprintf(stderr, "ERROR: synth.open() failed for CM-32L ROMs\n");
        return 1;
    }
    synth.setReverbEnabled(false);
    synth.setDACInputMode(MT32Emu::DACInputMode_NICE);
    synth.setNicePanningEnabled(true);
    synth.setOutputGain(1.0f);

    const uint16_t sampleRate = static_cast<uint16_t>(synth.getStereoOutputSampleRate());
    std::printf("Opened CM-32L via libmt32emu %s (output rate: %u Hz)\n",
                MT32Emu::Synth::getLibraryVersionString(), sampleRate);

    fs::path cfgPath = outDir / "MT32.CFG";
    std::ofstream cfg(cfgPath, std::ios::trunc);
    if (!cfg) {
        std::fprintf(stderr, "ERROR: cannot write %s\n", cfgPath.c_str());
        return 1;
    }
    cfg << "# HX-DOS-X Pre-baked Roland CM-32L GF1 Patch Bank (8.3 FAT compatible)\n";
    cfg << "bank 0\n";

    int melOk = 0, melLooped = 0, melOneshot = 0;
    uint64_t totalBytes = 0;
    uint64_t minBytes = UINT64_MAX, maxBytes = 0;

    // 1. Melodic patches 0..127 (Part 1 default = MIDI Ch 2 / status byte 0xC1, 0x91)
    for (int prog = 0; prog < 128; ++prog) {
        sendResetAndFlush(synth);
        // Center pan on Ch 2 (CC10=64) so mono sum is balanced
        synth.playMsgNow(0x00400AB1u);
        synth.playMsgNow(0x000000C1u | (static_cast<uint32_t>(prog) << 8));
        uint8_t rootNote = rootNoteForProgram(prog);
        synth.playMsgNow(0x006E0091u | (static_cast<uint32_t>(rootNote) << 8));

        const char *rawName = synth.getPatchName(0);
        std::string pname = (rawName && rawName[0]) ? rawName : "CM32L";

        std::vector<int16_t> pcm = renderMono(synth, kMelodicRender);
        trimLeading(pcm, 1024);

        int16_t peak = findPeak(pcm);
        normalizePeak(pcm, 28000);
        int16_t normPeak = findPeak(pcm);
        double tailRms = regionRms(pcm, 24000, 33600);

        bool looped = false;
        size_t lpS = 0, lpE = 0;
        if (normPeak > 0 && tailRms >= static_cast<double>(normPeak) * 0.04 && tailRms >= 200.0) {
            if (findSeamlessLoop(pcm, lpS, lpE)) {
                looped = true;
                // Gentle 32-sample crossfade into loopStart at tail of loop
                const size_t xfade = 32;
                if (lpE > lpS + xfade && lpS >= xfade) {
                    for (size_t k = 0; k < xfade; ++k) {
                        double t = static_cast<double>(k + 1) / static_cast<double>(xfade + 1);
                        double a = static_cast<double>(pcm[lpE - xfade + k]);
                        double b = static_cast<double>(pcm[lpS - xfade + k]);
                        pcm[lpE - xfade + k] = static_cast<int16_t>(std::lround(a * (1.0 - t) + b * t));
                    }
                }
                pcm.resize(lpE);
            }
        }
        if (!looped) {
            trimTrailing(pcm, 64, 2048);
            if (pcm.size() > kMaxSamples) {
                pcm.resize(kMaxSamples);
                // Short fade-out to avoid truncation click
                const size_t fade = 128;
                for (size_t k = 0; k < fade; ++k) {
                    double t = static_cast<double>(fade - k) / static_cast<double>(fade);
                    pcm[kMaxSamples - fade + k] = static_cast<int16_t>(
                        std::lround(static_cast<double>(pcm[kMaxSamples - fade + k]) * t));
                }
            }
        }

        char fname[16];
        char baseName[16];
        std::snprintf(baseName, sizeof(baseName), "M%03d", prog);
        std::snprintf(fname, sizeof(fname), "M%03d.PAT", prog);
        fs::path patPath = outDir / fname;

        if (!writePatFile(patPath, pname, pcm, sampleRate, kMidiNoteMhz[rootNote],
                          looped, lpS, lpE)) {
            std::fprintf(stderr, "ERROR: failed writing %s\n", patPath.c_str());
            return 1;
        }
        uint64_t fsz = fs::file_size(patPath);
        totalBytes += fsz;
        if (fsz < minBytes) minBytes = fsz;
        if (fsz > maxBytes) maxBytes = fsz;

        cfg << prog << " " << baseName << " # " << pname
            << " (root=" << static_cast<int>(rootNote)
            << (looped ? " loop" : " shot") << " rawpk=" << peak << ")\n";
        melOk++;
        if (looped) melLooped++; else melOneshot++;
    }

    // 2. Rhythm & CM-32L SFX keys 27..90 (Ch 10 / status byte 0x99)
    cfg << "\ndrumset 0\n";
    int drumOk = 0;
    for (int note = 27; note <= 90; ++note) {
        sendResetAndFlush(synth);
        synth.playMsgNow(0x006E0099u | (static_cast<uint32_t>(note) << 8));
        std::vector<int16_t> pcm = renderMono(synth, kDrumRender);
        trimLeading(pcm, 1024);

        int16_t peak = findPeak(pcm);
        if (peak < 128) {
            continue;
        }
        normalizePeak(pcm, 28000);
        trimTrailing(pcm, 64, 1024);
        if (pcm.size() > kMaxSamples) {
            pcm.resize(kMaxSamples);
            const size_t fade = 128;
            for (size_t k = 0; k < fade; ++k) {
                double t = static_cast<double>(fade - k) / static_cast<double>(fade);
                pcm[kMaxSamples - fade + k] = static_cast<int16_t>(
                    std::lround(static_cast<double>(pcm[kMaxSamples - fade + k]) * t));
            }
        }

        char fname[16];
        char baseName[16];
        char dname[16];
        std::snprintf(baseName, sizeof(baseName), "D%03d", note);
        std::snprintf(fname, sizeof(fname), "D%03d.PAT", note);
        std::snprintf(dname, sizeof(dname), "DRUM%02d", note);
        fs::path patPath = outDir / fname;

        // Drum root_frequency = 440000 mHz matches hx_gus_midi.c (g_midi_note_mhz[69])
        if (!writePatFile(patPath, dname, pcm, sampleRate, 440000u, false, 0, pcm.size())) {
            std::fprintf(stderr, "ERROR: failed writing %s\n", patPath.c_str());
            return 1;
        }
        uint64_t fsz = fs::file_size(patPath);
        totalBytes += fsz;
        if (fsz < minBytes) minBytes = fsz;
        if (fsz > maxBytes) maxBytes = fsz;

        cfg << note << " " << baseName << " # " << dname << " (rawpk=" << peak << ")\n";
        drumOk++;
    }

    cfg.close();
    synth.close();
    MT32Emu::ROMImage::freeROMImage(ctrlImg);
    MT32Emu::ROMImage::freeROMImage(pcmImg);

    int totalFiles = melOk + drumOk;
    std::printf("Done: %d melodic (%d looped, %d one-shot) + %d drum/SFX = %d .PAT files\n",
                melOk, melLooped, melOneshot, drumOk, totalFiles);
    if (totalFiles > 0) {
        std::printf("Size: total=%.2f MB, min=%llu B, avg=%llu B, max=%llu B\n",
                    static_cast<double>(totalBytes) / (1024.0 * 1024.0),
                    static_cast<unsigned long long>(minBytes),
                    static_cast<unsigned long long>(totalBytes / totalFiles),
                    static_cast<unsigned long long>(maxBytes));
    }
    return 0;
}
