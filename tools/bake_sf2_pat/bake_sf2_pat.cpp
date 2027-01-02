// Zero-dependency SoundFont 2.01 (.SF2) -> Gravis Ultrasound GF1PATCH110 (.PAT + GM.CFG) Baker
// Standard C++17 only (no external libraries). Builds cleanly with Windows clang++ or Linux g++.
//
// Usage:
//   bake_sf2_pat <input.sf2> <out_dir> [--max-bytes 32000] [--max-rate 22050] [--max-splits 2]
//   bake_sf2_pat --make-test-sf2 <out.sf2>
//
// Output layout (8.3 FAT compatible):
//   G000.PAT .. G127.PAT  (Bank 0 melodic presets)
//   D027.PAT .. D087.PAT  (Bank 128 Preset 0 percussion key zones)
//   GM.CFG                (Timidity/GUS style config loaded via SET HX_GM_CFG=...)

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

#pragma pack(push, 1)
// --- Gravis Ultrasound GF1PATCH110 structures ---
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

// --- SoundFont 2.01 pdta structures ---
struct SfPresetHeader {
    char     achPresetName[20];
    uint16_t wPreset;
    uint16_t wBank;
    uint16_t wPresetBagNdx;
    uint32_t dwLibrary;
    uint32_t dwGenre;
    uint32_t dwMorphology;
};
static_assert(sizeof(SfPresetHeader) == 38, "SfPresetHeader must be 38 bytes");

struct SfBag {
    uint16_t wGenNdx;
    uint16_t wModNdx;
};
static_assert(sizeof(SfBag) == 4, "SfBag must be 4 bytes");

struct SfGenList {
    uint16_t sfGenOper;
    uint16_t genAmount; // lo byte = lo, hi byte = hi, or int16_t
};
static_assert(sizeof(SfGenList) == 4, "SfGenList must be 4 bytes");

struct SfInst {
    char     achInstName[20];
    uint16_t wInstBagNdx;
};
static_assert(sizeof(SfInst) == 22, "SfInst must be 22 bytes");

struct SfSample {
    char     achSampleName[20];
    uint32_t dwStart;
    uint32_t dwEnd;
    uint32_t dwStartloop;
    uint32_t dwEndloop;
    uint32_t dwSampleRate;
    uint8_t  byOriginalKey;
    int8_t   chCorrection;
    uint16_t wSampleLink;
    uint16_t sfSampleType;
};
static_assert(sizeof(SfSample) == 46, "SfSample must be 46 bytes");
#pragma pack(pop)

// SF2 Generator IDs used
enum SfGenOper : uint16_t {
    GEN_START_ADDRS_OFFSET      = 0,
    GEN_END_ADDRS_OFFSET        = 1,
    GEN_STARTLOOP_ADDRS_OFFSET  = 2,
    GEN_ENDLOOP_ADDRS_OFFSET    = 3,
    GEN_START_ADDRS_COARSE      = 4,
    GEN_END_ADDRS_COARSE        = 12,
    GEN_PAN                     = 17,
    GEN_STARTLOOP_ADDRS_COARSE  = 45,
    GEN_INITIAL_ATTEN           = 48,
    GEN_RELEASE_VOL_ENV         = 38,
    GEN_ENDLOOP_ADDRS_COARSE    = 50,
    GEN_COARSE_TUNE             = 51,
    GEN_FINE_TUNE               = 52,
    GEN_SAMPLE_ID               = 53,
    GEN_SAMPLE_MODES            = 54,
    GEN_SCALE_TUNING            = 56,
    GEN_OVERRIDING_ROOT_KEY     = 58,
    GEN_INSTRUMENT              = 41,
    GEN_KEY_RANGE               = 43,
    GEN_VEL_RANGE               = 44,
};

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

static uint32_t readU32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static void appendU32(std::vector<uint8_t> &buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

static void appendFourCC(std::vector<uint8_t> &buf, const char cc[4]) {
    buf.insert(buf.end(), cc, cc + 4);
}

static void appendChunk(std::vector<uint8_t> &dst, const char id[4], const void *data, size_t len) {
    appendFourCC(dst, id);
    appendU32(dst, static_cast<uint32_t>(len));
    const uint8_t *p = static_cast<const uint8_t *>(data);
    dst.insert(dst.end(), p, p + len);
    if (len & 1u) dst.push_back(0u);
}

static void appendList(std::vector<uint8_t> &dst, const char listType[4], const std::vector<uint8_t> &payload) {
    appendFourCC(dst, "LIST");
    appendU32(dst, static_cast<uint32_t>(4u + payload.size()));
    appendFourCC(dst, listType);
    dst.insert(dst.end(), payload.begin(), payload.end());
    if (payload.size() & 1u) dst.push_back(0u);
}

static std::string cleanName(const char *s, size_t maxLen) {
    size_t n = 0;
    while (n < maxLen && s[n] != '\0') ++n;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) --n;
    return std::string(s, n);
}

static bool tagEq(const uint8_t *p, const char tag[4]) {
    return std::memcmp(p, tag, 4) == 0;
}

static uint32_t noteToMhz(double midiNote) {
    double hz = 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
    double mhz = std::round(hz * 1000.0);
    if (mhz < 1000.0) mhz = 1000.0;
    if (mhz > 20000000.0) mhz = 20000000.0;
    return static_cast<uint32_t>(mhz);
}

struct ZoneState {
    int keyLo = 0;
    int keyHi = 127;
    int velLo = 0;
    int velHi = 127;
    int startOff = 0;
    int endOff = 0;
    int startLoopOff = 0;
    int endLoopOff = 0;
    int startCoarse = 0;
    int endCoarse = 0;
    int startLoopCoarse = 0;
    int endLoopCoarse = 0;
    int pan = 0;          // -500..500
    int initAtten = 0;    // centibels
    int releaseVolEnv = 0; // timecents (SF2 generator 38)
    bool hasReleaseVolEnv = false;
    int coarseTune = 0;   // semitones
    int fineTune = 0;     // cents
    int scaleTuning = 100;
    int overridingRoot = -1;
    int sampleModes = 0;  // 0=oneshot, 1=loop, 3=loop_sustain
    int instrument = -1;
    int sampleId = -1;

    void applyGen(const SfGenList &g, bool isPreset) {
        int16_t sv = static_cast<int16_t>(g.genAmount);
        uint8_t lo = static_cast<uint8_t>(g.genAmount & 0xFFu);
        uint8_t hi = static_cast<uint8_t>((g.genAmount >> 8) & 0xFFu);
        switch (g.sfGenOper) {
            case GEN_KEY_RANGE:
                keyLo = std::max(keyLo, static_cast<int>(lo));
                keyHi = std::min(keyHi, static_cast<int>(hi));
                break;
            case GEN_VEL_RANGE:
                velLo = std::max(velLo, static_cast<int>(lo));
                velHi = std::min(velHi, static_cast<int>(hi));
                break;
            case GEN_START_ADDRS_OFFSET:
                if (isPreset) startOff += sv; else startOff = sv;
                break;
            case GEN_END_ADDRS_OFFSET:
                if (isPreset) endOff += sv; else endOff = sv;
                break;
            case GEN_STARTLOOP_ADDRS_OFFSET:
                if (isPreset) startLoopOff += sv; else startLoopOff = sv;
                break;
            case GEN_ENDLOOP_ADDRS_OFFSET:
                if (isPreset) endLoopOff += sv; else endLoopOff = sv;
                break;
            case GEN_START_ADDRS_COARSE:
                if (isPreset) startCoarse += sv; else startCoarse = sv;
                break;
            case GEN_END_ADDRS_COARSE:
                if (isPreset) endCoarse += sv; else endCoarse = sv;
                break;
            case GEN_STARTLOOP_ADDRS_COARSE:
                if (isPreset) startLoopCoarse += sv; else startLoopCoarse = sv;
                break;
            case GEN_ENDLOOP_ADDRS_COARSE:
                if (isPreset) endLoopCoarse += sv; else endLoopCoarse = sv;
                break;
            case GEN_PAN:
                if (isPreset) pan += sv;
                else pan = sv;
                break;
            case GEN_INITIAL_ATTEN:
                if (isPreset) initAtten += sv;
                else initAtten = sv;
                break;
            case GEN_RELEASE_VOL_ENV:
                if (isPreset) {
                    releaseVolEnv += sv;
                } else {
                    releaseVolEnv = sv;
                    hasReleaseVolEnv = true;
                }
                break;
            case GEN_COARSE_TUNE:
                if (isPreset) coarseTune += sv;
                else coarseTune = sv;
                break;
            case GEN_FINE_TUNE:
                if (isPreset) fineTune += sv;
                else fineTune = sv;
                break;
            case GEN_SCALE_TUNING:
                if (isPreset) scaleTuning += sv;
                else scaleTuning = sv;
                break;
            case GEN_OVERRIDING_ROOT_KEY:
                if (!isPreset && sv >= 0 && sv <= 127) overridingRoot = sv;
                break;
            case GEN_SAMPLE_MODES:
                if (!isPreset) sampleModes = g.genAmount;
                break;
            case GEN_INSTRUMENT:
                if (isPreset) instrument = g.genAmount;
                break;
            case GEN_SAMPLE_ID:
                if (!isPreset) sampleId = g.genAmount;
                break;
            default:
                break;
        }
    }

    void mergePresetMod(const ZoneState &pz) {
        keyLo = std::max(keyLo, pz.keyLo);
        keyHi = std::min(keyHi, pz.keyHi);
        velLo = std::max(velLo, pz.velLo);
        velHi = std::min(velHi, pz.velHi);
        pan += pz.pan;
        initAtten += pz.initAtten;
        if (!hasReleaseVolEnv) {
            releaseVolEnv = -4200; /* ~88 ms default smooth release */
        }
        releaseVolEnv += pz.releaseVolEnv;
        coarseTune += pz.coarseTune;
        fineTune += pz.fineTune;
    }
};

struct Sf2Bank {
    std::string name;
    std::vector<int16_t> smpl;
    std::vector<SfPresetHeader> phdr;
    std::vector<SfBag> pbag;
    std::vector<SfGenList> pgen;
    std::vector<SfInst> inst;
    std::vector<SfBag> ibag;
    std::vector<SfGenList> igen;
    std::vector<SfSample> shdr;
};

template <typename T>
static void loadVec(const uint8_t *data, size_t size, std::vector<T> &out) {
    size_t count = size / sizeof(T);
    out.resize(count);
    if (count > 0) {
        std::memcpy(out.data(), data, count * sizeof(T));
    }
}

static bool loadSf2(const fs::path &path, Sf2Bank &bank) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        std::fprintf(stderr, "ERROR: cannot open SF2 file: %s\n", path.string().c_str());
        return false;
    }
    std::streamsize fsize = ifs.tellg();
    if (fsize < 12) {
        std::fprintf(stderr, "ERROR: SF2 file too small\n");
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(static_cast<size_t>(fsize));
    if (!ifs.read(reinterpret_cast<char *>(raw.data()), fsize)) {
        std::fprintf(stderr, "ERROR: failed reading SF2 file\n");
        return false;
    }

    if (!tagEq(raw.data(), "RIFF") || !tagEq(raw.data() + 8, "sfbk")) {
        std::fprintf(stderr, "ERROR: not a valid RIFF sfbk file\n");
        return false;
    }

    uint32_t riffLen = readU32(raw.data() + 4);
    size_t endOff = std::min<size_t>(raw.size(), static_cast<size_t>(riffLen) + 8u);
    size_t pos = 12;

    while (pos + 8 <= endOff) {
        const uint8_t *chId = raw.data() + pos;
        uint32_t chSize = readU32(raw.data() + pos + 4);
        pos += 8;
        if (pos + chSize > endOff) chSize = static_cast<uint32_t>(endOff - pos);

        if (tagEq(chId, "LIST") && chSize >= 4) {
            const uint8_t *lType = raw.data() + pos;
            size_t subPos = pos + 4;
            size_t subEnd = pos + chSize;
            while (subPos + 8 <= subEnd) {
                const uint8_t *sId = raw.data() + subPos;
                uint32_t sSize = readU32(raw.data() + subPos + 4);
                subPos += 8;
                if (subPos + sSize > subEnd) sSize = static_cast<uint32_t>(subEnd - subPos);
                const uint8_t *sData = raw.data() + subPos;

                if (tagEq(lType, "INFO") && tagEq(sId, "INAM")) {
                    bank.name = cleanName(reinterpret_cast<const char *>(sData), sSize);
                } else if (tagEq(lType, "sdta") && tagEq(sId, "smpl")) {
                    size_t nSmp = sSize / sizeof(int16_t);
                    bank.smpl.resize(nSmp);
                    if (nSmp > 0) std::memcpy(bank.smpl.data(), sData, nSmp * sizeof(int16_t));
                } else if (tagEq(lType, "pdta")) {
                    if (tagEq(sId, "phdr")) loadVec(sData, sSize, bank.phdr);
                    else if (tagEq(sId, "pbag")) loadVec(sData, sSize, bank.pbag);
                    else if (tagEq(sId, "pgen")) loadVec(sData, sSize, bank.pgen);
                    else if (tagEq(sId, "inst")) loadVec(sData, sSize, bank.inst);
                    else if (tagEq(sId, "ibag")) loadVec(sData, sSize, bank.ibag);
                    else if (tagEq(sId, "igen")) loadVec(sData, sSize, bank.igen);
                    else if (tagEq(sId, "shdr")) loadVec(sData, sSize, bank.shdr);
                }
                subPos += sSize + (sSize & 1u);
            }
        }
        pos += chSize + (chSize & 1u);
    }

    if (bank.smpl.empty() || bank.phdr.size() < 2 || bank.pbag.empty() ||
        bank.inst.size() < 2 || bank.ibag.empty() || bank.shdr.size() < 2) {
        std::fprintf(stderr, "ERROR: SF2 missing required sdta/pdta chunks\n");
        return false;
    }
    return true;
}

struct BakedWave {
    std::string          waveName;
    std::vector<int16_t> pcm;
    uint16_t             sampleRate = 22050;
    uint32_t             lowFreqMhz = 0;
    uint32_t             highFreqMhz = 20000000;
    uint32_t             rootFreqMhz = 440000;
    uint8_t              balance = 7;
    uint8_t              modes = 0x01; // 16-bit signed (+0x04 if looped)
    uint8_t              releaseRate = 0x48;
    size_t               loopStart = 0;
    size_t               loopEnd = 0;
};

struct ResolvedZone {
    ZoneState z;
    int       sampleIdx = -1;
    bool      isStereoPair = false;
    int       linkedIdx = -1;
};

static std::vector<ResolvedZone> resolvePresetZones(const Sf2Bank &bank, size_t presetIdx) {
    std::vector<ResolvedZone> out;
    if (presetIdx + 1 >= bank.phdr.size()) return out;

    const auto &ph = bank.phdr[presetIdx];
    const auto &phNext = bank.phdr[presetIdx + 1];
    size_t pBag0 = ph.wPresetBagNdx;
    size_t pBag1 = std::min<size_t>(phNext.wPresetBagNdx, bank.pbag.size() - 1);
    if (pBag0 >= pBag1) return out;

    ZoneState pGlobal;
    size_t pZoneStart = pBag0;
    {
        size_t g0 = bank.pbag[pBag0].wGenNdx;
        size_t g1 = std::min<size_t>(bank.pbag[pBag0 + 1].wGenNdx, bank.pgen.size());
        bool hasInst = false;
        ZoneState tmp;
        for (size_t gi = g0; gi < g1; ++gi) {
            if (bank.pgen[gi].sfGenOper == GEN_INSTRUMENT) hasInst = true;
            tmp.applyGen(bank.pgen[gi], true);
        }
        if (!hasInst) {
            pGlobal = tmp;
            pZoneStart = pBag0 + 1;
        }
    }

    for (size_t pb = pZoneStart; pb < pBag1; ++pb) {
        size_t g0 = bank.pbag[pb].wGenNdx;
        size_t g1 = std::min<size_t>(bank.pbag[pb + 1].wGenNdx, bank.pgen.size());
        ZoneState pz = pGlobal;
        for (size_t gi = g0; gi < g1; ++gi) {
            pz.applyGen(bank.pgen[gi], true);
        }
        if (pz.instrument < 0 || static_cast<size_t>(pz.instrument) + 1 >= bank.inst.size()) continue;
        if (pz.keyLo > pz.keyHi || pz.velLo > pz.velHi) continue;

        size_t instIdx = static_cast<size_t>(pz.instrument);
        size_t iBag0 = bank.inst[instIdx].wInstBagNdx;
        size_t iBag1 = std::min<size_t>(bank.inst[instIdx + 1].wInstBagNdx, bank.ibag.size() - 1);
        if (iBag0 >= iBag1) continue;

        ZoneState iGlobal;
        size_t iZoneStart = iBag0;
        {
            size_t ig0 = bank.ibag[iBag0].wGenNdx;
            size_t ig1 = std::min<size_t>(bank.ibag[iBag0 + 1].wGenNdx, bank.igen.size());
            bool hasSmp = false;
            ZoneState tmp;
            for (size_t gi = ig0; gi < ig1; ++gi) {
                if (bank.igen[gi].sfGenOper == GEN_SAMPLE_ID) hasSmp = true;
                tmp.applyGen(bank.igen[gi], false);
            }
            if (!hasSmp) {
                iGlobal = tmp;
                iZoneStart = iBag0 + 1;
            }
        }

        // Collect all valid instrument zones for this instrument first so stereo pairs
        // can be resolved safely even when wSampleLink headers are broken (e.g. FluidR3_GM).
        struct InstZoneItem {
            ZoneState z;
            int       sampleIdx = -1;
            uint16_t  sampleType = 0;
            uint16_t  sampleLink = 0;
        };
        std::vector<InstZoneItem> items;
        for (size_t ib = iZoneStart; ib < iBag1; ++ib) {
            size_t ig0 = bank.ibag[ib].wGenNdx;
            size_t ig1 = std::min<size_t>(bank.ibag[ib + 1].wGenNdx, bank.igen.size());
            ZoneState iz = iGlobal;
            for (size_t gi = ig0; gi < ig1; ++gi) {
                iz.applyGen(bank.igen[gi], false);
            }
            if (iz.sampleId < 0 || static_cast<size_t>(iz.sampleId) + 1 >= bank.shdr.size()) continue;
            iz.mergePresetMod(pz);
            if (iz.keyLo > iz.keyHi || iz.velLo > iz.velHi) continue;

            const auto &sh = bank.shdr[static_cast<size_t>(iz.sampleId)];
            items.push_back({ iz, iz.sampleId, sh.sfSampleType, sh.wSampleLink });
        }

        std::vector<bool> consumed(items.size(), false);
        for (size_t i = 0; i < items.size(); ++i) {
            if (consumed[i]) continue;
            const auto &it = items[i];
            const auto &shL = bank.shdr[static_cast<size_t>(it.sampleIdx)];

            ResolvedZone rz;
            rz.z = it.z;
            rz.sampleIdx = it.sampleIdx;

            if (it.sampleType == 4u) {
                // 1. Validate mutual SF2 2.01 L<->R sample link header
                uint16_t lnk = it.sampleLink;
                bool mutualOk = (lnk != static_cast<uint16_t>(it.sampleIdx)) &&
                                (static_cast<size_t>(lnk) + 1 < bank.shdr.size()) &&
                                (bank.shdr[lnk].sfSampleType == 2u) &&
                                (bank.shdr[lnk].wSampleLink == static_cast<uint16_t>(it.sampleIdx));
                if (mutualOk) {
                    int matchJ = -1;
                    for (size_t j = 0; j < items.size(); ++j) {
                        if (j == i || consumed[j]) continue;
                        if (items[j].sampleIdx == static_cast<int>(lnk)) {
                            if (matchJ < 0 ||
                                (items[j].z.keyLo == it.z.keyLo && items[j].z.keyHi == it.z.keyHi &&
                                 items[j].z.velLo == it.z.velLo && items[j].z.velHi == it.z.velHi)) {
                                matchJ = static_cast<int>(j);
                                if (items[j].z.keyLo == it.z.keyLo && items[j].z.keyHi == it.z.keyHi &&
                                    items[j].z.velLo == it.z.velLo && items[j].z.velHi == it.z.velHi) {
                                    break;
                                }
                            }
                        }
                    }
                    if (matchJ >= 0) {
                        consumed[static_cast<size_t>(matchJ)] = true;
                        rz.z.pan = (it.z.pan + items[static_cast<size_t>(matchJ)].z.pan) / 2;
                    } else {
                        rz.z.pan = 0;
                    }
                    rz.isStereoPair = true;
                    rz.linkedIdx = static_cast<int>(lnk);
                } else {
                    // 2. Fallback pairing when wSampleLink is broken/0 (e.g. FluidR3_GM)
                    int64_t lenL = static_cast<int64_t>(shL.dwEnd) - static_cast<int64_t>(shL.dwStart);
                    int matchJ = -1;
                    int bestRank = 0;
                    for (size_t j = 0; j < items.size(); ++j) {
                        if (j == i || consumed[j]) continue;
                        const auto &jt = items[j];
                        if (jt.sampleType != 2u) continue;
                        if (jt.z.keyLo != it.z.keyLo || jt.z.keyHi != it.z.keyHi ||
                            jt.z.velLo != it.z.velLo || jt.z.velHi != it.z.velHi ||
                            jt.z.overridingRoot != it.z.overridingRoot ||
                            jt.z.coarseTune != it.z.coarseTune ||
                            jt.z.fineTune != it.z.fineTune) {
                            continue;
                        }
                        const auto &shR = bank.shdr[static_cast<size_t>(jt.sampleIdx)];
                        int64_t lenR = static_cast<int64_t>(shR.dwEnd) - static_cast<int64_t>(shR.dwStart);
                        if (shR.dwSampleRate != shL.dwSampleRate || lenR != lenL) continue;

                        int rank = 1;
                        if (jt.sampleIdx == it.sampleIdx + 1) rank = 3;
                        else if (j == i + 1) rank = 2;
                        if (rank > bestRank) {
                            bestRank = rank;
                            matchJ = static_cast<int>(j);
                            if (rank == 3) break;
                        }
                    }
                    if (matchJ >= 0) {
                        consumed[static_cast<size_t>(matchJ)] = true;
                        rz.isStereoPair = true;
                        rz.linkedIdx = items[static_cast<size_t>(matchJ)].sampleIdx;
                        rz.z.pan = (it.z.pan + items[static_cast<size_t>(matchJ)].z.pan) / 2;
                    } else {
                        // 3. Unpaired left channel: keep mono (never mix with shdr[0])
                        rz.isStereoPair = false;
                        rz.linkedIdx = -1;
                    }
                }
            }
            consumed[i] = true;
            out.push_back(rz);
        }
    }

    return out;
}

// Anti-aliased box-averaged linear downsample when shrinking sample rate (e.g. 44.1 -> 22.05 kHz)
static std::vector<int16_t> resampleAntiAliased(const std::vector<int16_t> &src, double ratio) {
    if (src.empty()) return {};
    if (ratio >= 0.9999) return src;
    size_t dstLen = std::max<size_t>(16, static_cast<size_t>(std::llround(static_cast<double>(src.size()) * ratio)));
    std::vector<int16_t> dst(dstLen);
    double inv = 1.0 / ratio;
    for (size_t i = 0; i < dstLen; ++i) {
        double p0 = static_cast<double>(i) * inv;
        double p1 = static_cast<double>(i + 1) * inv;
        size_t s0 = static_cast<size_t>(std::floor(p0));
        size_t s1 = static_cast<size_t>(std::ceil(p1));
        if (s1 > src.size()) s1 = src.size();
        if (s0 >= s1) {
            dst[i] = src[std::min(s0, src.size() - 1)];
            continue;
        }
        double acc = 0.0;
        double wsum = 0.0;
        for (size_t k = s0; k < s1; ++k) {
            double left  = std::max(p0, static_cast<double>(k));
            double right = std::min(p1, static_cast<double>(k + 1));
            double w = right - left;
            if (w > 0.0) {
                acc += static_cast<double>(src[k]) * w;
                wsum += w;
            }
        }
        double v = (wsum > 0.0) ? (acc / wsum) : static_cast<double>(src[s0]);
        int32_t iv = static_cast<int32_t>(std::lround(v));
        dst[i] = static_cast<int16_t>(std::clamp(iv, -32768, 32767));
    }
    return dst;
}

// Find a seamless zero-crossing-aligned sub-loop inside [rangeStart, rangeEnd)
static bool findSubLoop(const std::vector<int16_t> &pcm,
                        size_t rangeStart,
                        size_t rangeEnd,
                        size_t minLoop,
                        size_t maxLoop,
                        size_t &outStart,
                        size_t &outEnd) {
    if (rangeEnd > pcm.size()) rangeEnd = pcm.size();
    if (rangeEnd <= rangeStart + minLoop + 64) return false;

    std::vector<size_t> zc;
    for (size_t i = rangeStart; i + 32 < rangeEnd; ++i) {
        if (pcm[i] <= 0 && pcm[i + 1] > 0) {
            zc.push_back(i + 1);
        }
    }
    if (zc.size() < 2) return false;

    double bestErr = 1e30;
    size_t bestS = 0, bestE = 0;
    const size_t win = 32;
    const size_t startScanLimit = std::min(zc.size(), static_cast<size_t>(64));

    for (size_t a = 0; a < startScanLimit; ++a) {
        size_t s = zc[a];
        if (s + minLoop >= rangeEnd) break;
        for (size_t b = a + 1; b < zc.size(); ++b) {
            size_t e = zc[b];
            size_t len = e - s;
            if (len < minLoop) continue;
            if (len > maxLoop || e + win >= rangeEnd) break;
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

    if (bestE <= bestS + minLoop) return false;
    outStart = bestS;
    outEnd   = bestE;
    return true;
}

static uint8_t secondsToGf1ReleaseRate(double sec) {
    sec = std::clamp(sec, 0.04, 0.90);
    // GF1 14-voice ramp equation: t = 3200 * (8^R) / (44100 * M)
    for (int r = 0; r <= 2; ++r) {
        double scale = 3200.0 * std::pow(8.0, r) / 44100.0;
        int m = static_cast<int>(std::lround(scale / sec));
        if (m >= 5 && m <= 63) {
            return static_cast<uint8_t>((r << 6) | m);
        }
    }
    return 0x85u; // R=2, M=5 (~0.9 s fallback)
}

static bool bakeZoneWave(const Sf2Bank &bank,
                         const ResolvedZone &rz,
                         bool isDrum,
                         int drumNote,
                         size_t maxSamples,
                         uint32_t maxRate,
                         BakedWave &bw) {
    const auto &sh = bank.shdr[static_cast<size_t>(rz.sampleIdx)];
    int64_t totalSmpl = static_cast<int64_t>(bank.smpl.size());

    int64_t sStart = static_cast<int64_t>(sh.dwStart) + rz.z.startOff + static_cast<int64_t>(rz.z.startCoarse) * 32768;
    int64_t sEnd   = static_cast<int64_t>(sh.dwEnd)   + rz.z.endOff   + static_cast<int64_t>(rz.z.endCoarse) * 32768;
    int64_t lpS    = static_cast<int64_t>(sh.dwStartloop) + rz.z.startLoopOff + static_cast<int64_t>(rz.z.startLoopCoarse) * 32768;
    int64_t lpE    = static_cast<int64_t>(sh.dwEndloop)   + rz.z.endLoopOff   + static_cast<int64_t>(rz.z.endLoopCoarse) * 32768;

    sStart = std::clamp<int64_t>(sStart, 0, totalSmpl);
    sEnd   = std::clamp<int64_t>(sEnd, sStart, totalSmpl);
    if (sEnd - sStart < 16) return false;

    size_t len = static_cast<size_t>(sEnd - sStart);
    std::vector<int16_t> pcm(len);
    if (rz.isStereoPair && rz.linkedIdx >= 0 && static_cast<size_t>(rz.linkedIdx) + 1 < bank.shdr.size()) {
        const auto &shR = bank.shdr[static_cast<size_t>(rz.linkedIdx)];
        int64_t rStart = static_cast<int64_t>(shR.dwStart) + rz.z.startOff + static_cast<int64_t>(rz.z.startCoarse) * 32768;
        int64_t rEnd   = static_cast<int64_t>(shR.dwEnd)   + rz.z.endOff   + static_cast<int64_t>(rz.z.endCoarse) * 32768;
        rStart = std::clamp<int64_t>(rStart, 0, totalSmpl);
        rEnd   = std::clamp<int64_t>(rEnd, rStart, totalSmpl);
        size_t rLen = static_cast<size_t>(rEnd - rStart);
        for (size_t i = 0; i < len; ++i) {
            int32_t l = bank.smpl[static_cast<size_t>(sStart) + i];
            int32_t r = (i < rLen) ? bank.smpl[static_cast<size_t>(rStart) + i] : l;
            pcm[i] = static_cast<int16_t>((l + r) / 2);
        }
    } else {
        std::memcpy(pcm.data(), bank.smpl.data() + static_cast<size_t>(sStart), len * sizeof(int16_t));
    }

    bool looped = ((rz.z.sampleModes & 1) != 0) && !isDrum;
    size_t relLpS = 0, relLpE = pcm.size();
    if (looped && lpE > lpS + 16 && lpS >= sStart && lpE <= sEnd) {
        relLpS = static_cast<size_t>(lpS - sStart);
        relLpE = static_cast<size_t>(lpE - sStart);
        if (relLpE < pcm.size()) pcm.resize(relLpE);
    } else {
        looped = false;
    }

    // Trim tiny leading silence (<= 16, up to 512 samples) while shifting loop markers
    size_t leadTrim = 0;
    size_t leadLimit = std::min<size_t>(512, pcm.size() > 64 ? pcm.size() - 64 : 0);
    if (looped && relLpS < leadLimit) leadLimit = relLpS;
    while (leadTrim < leadLimit && std::abs(static_cast<int32_t>(pcm[leadTrim])) <= 16) {
        ++leadTrim;
    }
    if (leadTrim > 0) {
        pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(leadTrim));
        if (looped) {
            relLpS -= leadTrim;
            relLpE -= leadTrim;
        }
    }

    uint32_t rate = (sh.dwSampleRate > 0u) ? sh.dwSampleRate : 22050u;
    // Anti-aliased downsample if exceeding maxRate (e.g. 44.1 -> 22.05 kHz)
    if (rate > maxRate) {
        double r = static_cast<double>(maxRate) / static_cast<double>(rate);
        pcm = resampleAntiAliased(pcm, r);
        relLpS = static_cast<size_t>(std::llround(static_cast<double>(relLpS) * r));
        relLpE = pcm.size();
        rate = maxRate;
    }

    // Keep full maxRate (never crush sample rate!) when fitting into maxSamples
    if (pcm.size() > maxSamples) {
        if (looped && relLpE > relLpS + 16) {
            size_t loopLen = relLpE - relLpS;
            std::vector<int16_t> out;
            out.reserve(maxSamples);
            if (loopLen <= maxSamples - 2048) {
                // Subcase A: keep real attack prefix + splice smoothly into SF2's real loop
                size_t attackLen = maxSamples - loopLen;
                if (attackLen > relLpS) attackLen = relLpS;
                out.insert(out.end(), pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(attackLen));
                size_t newLpS = out.size();
                out.insert(out.end(), pcm.begin() + static_cast<std::ptrdiff_t>(relLpS),
                                      pcm.begin() + static_cast<std::ptrdiff_t>(relLpE));
                // 256-sample crossfade at attack -> loop splice
                size_t xfade = std::min<size_t>({static_cast<size_t>(256), attackLen, loopLen / 4});
                if (xfade > 0 && newLpS >= xfade && relLpS >= xfade) {
                    for (size_t k = 0; k < xfade; ++k) {
                        double t = static_cast<double>(k + 1) / static_cast<double>(xfade + 1);
                        double a = static_cast<double>(pcm[attackLen - xfade + k]);
                        double b = static_cast<double>(pcm[relLpS - xfade + k]);
                        out[newLpS - xfade + k] = static_cast<int16_t>(std::lround(a * (1.0 - t) + b * t));
                    }
                }
                pcm = std::move(out);
                relLpS = newLpS;
                relLpE = pcm.size();
            } else {
                // Subcase B: loop longer than budget — extract seamless zero-crossing sub-loop
                const size_t attackKeep = std::min<size_t>(3072, relLpS);
                const size_t availLoop  = maxSamples - attackKeep;
                const size_t minSub     = std::min<size_t>(4000, availLoop > 512 ? availLoop - 256 : availLoop / 2);
                size_t subS = relLpS, subE = std::min(relLpE, relLpS + availLoop);
                if (!findSubLoop(pcm, relLpS, relLpE, minSub, availLoop, subS, subE)) {
                    subS = relLpS;
                    subE = std::min(relLpE, relLpS + availLoop);
                }
                size_t subLen = subE - subS;
                out.insert(out.end(), pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(attackKeep));
                size_t newLpS = out.size();
                out.insert(out.end(), pcm.begin() + static_cast<std::ptrdiff_t>(subS),
                                      pcm.begin() + static_cast<std::ptrdiff_t>(subE));
                // 256-sample crossfade at attack -> sub-loop splice
                size_t xfade = std::min<size_t>({static_cast<size_t>(256), attackKeep, subLen / 4});
                if (xfade > 0 && newLpS >= xfade && subS >= xfade) {
                    for (size_t k = 0; k < xfade; ++k) {
                        double t = static_cast<double>(k + 1) / static_cast<double>(xfade + 1);
                        double a = static_cast<double>(pcm[attackKeep - xfade + k]);
                        double b = static_cast<double>(pcm[subS - xfade + k]);
                        out[newLpS - xfade + k] = static_cast<int16_t>(std::lround(a * (1.0 - t) + b * t));
                    }
                }
                pcm = std::move(out);
                relLpS = newLpS;
                relLpE = pcm.size();
            }
        } else {
            // One-shot: preserve full maxRate attack and fade out cleanly
            pcm.resize(maxSamples);
            size_t fade = std::min<size_t>(512, pcm.size() / 6);
            for (size_t k = 0; k < fade; ++k) {
                double t = static_cast<double>(fade - k) / static_cast<double>(fade);
                pcm[pcm.size() - fade + k] = static_cast<int16_t>(
                    std::lround(static_cast<double>(pcm[pcm.size() - fade + k]) * t));
            }
            looped = false;
        }
    }

    if (looped) {
        if (relLpS + 16 >= pcm.size()) {
            looped = false;
        } else {
            // Gentle 32-sample crossfade at loop end -> loop start wrap seam
            size_t xfade = std::min<size_t>({static_cast<size_t>(32), relLpS, (pcm.size() - relLpS) / 4});
            if (xfade > 0 && relLpS >= xfade) {
                for (size_t k = 0; k < xfade; ++k) {
                    double t = static_cast<double>(k + 1) / static_cast<double>(xfade + 1);
                    double a = static_cast<double>(pcm[pcm.size() - xfade + k]);
                    double b = static_cast<double>(pcm[relLpS - xfade + k]);
                    pcm[pcm.size() - xfade + k] = static_cast<int16_t>(std::lround(a * (1.0 - t) + b * t));
                }
            }
            relLpE = pcm.size();
        }
    }

    // Balanced SF2 level handling: gently boost very quiet recordings (capped 2.5x)
    // and apply Creative/FluidSynth 0.4x initialAttenuation scale (-attCb / 500)
    // so GeneralUser GS / FluidR3_GM play at natural loudness with intact mix balance.
    int32_t pk = 0;
    for (int16_t s : pcm) pk = std::max(pk, std::abs(static_cast<int32_t>(s)));
    double gain = 1.0;
    if (pk >= 128 && pk < 10000) {
        gain = std::min(2.5, 22000.0 / static_cast<double>(pk));
    }
    if (rz.z.initAtten > 0) {
        int attCb = std::min(rz.z.initAtten, 300);
        gain *= std::pow(10.0, -static_cast<double>(attCb) / 500.0);
    }
    if (std::fabs(gain - 1.0) > 0.01) {
        for (int16_t &s : pcm) {
            int32_t v = static_cast<int32_t>(std::lround(static_cast<double>(s) * gain));
            s = static_cast<int16_t>(std::clamp(v, -32768, 32767));
        }
    }

    int origKey = (rz.z.overridingRoot >= 0) ? rz.z.overridingRoot : static_cast<int>(sh.byOriginalKey);
    if (origKey > 127) origKey = 60;
    if (isDrum) {
        // hx_gus_midi.c always plays drums at note_mhz = A4 (440000 mHz).
        // Set rootFreqMhz = 440000 / playback_ratio so GF1 plays drums at exact SF2 pitch/speed.
        double semi = static_cast<double>(drumNote - origKey) * (static_cast<double>(rz.z.scaleTuning) / 100.0) +
                      static_cast<double>(rz.z.coarseTune) +
                      static_cast<double>(rz.z.fineTune + sh.chCorrection) / 100.0;
        double ratio = std::pow(2.0, semi / 12.0);
        double rootMhz = std::clamp(std::round(440000.0 / ratio), 1000.0, 20000000.0);
        bw.rootFreqMhz = static_cast<uint32_t>(rootMhz);
    } else {
        double rootMidi = static_cast<double>(origKey) -
                          static_cast<double>(rz.z.coarseTune) -
                          static_cast<double>(rz.z.fineTune + sh.chCorrection) / 100.0;
        bw.rootFreqMhz = noteToMhz(rootMidi);
    }

    int bal = 7 + (rz.z.pan * 7) / 500;
    bal = std::clamp(bal, 0, 15);

    bw.waveName    = cleanName(sh.achSampleName, 20);
    bw.pcm         = std::move(pcm);
    bw.sampleRate  = static_cast<uint16_t>(std::clamp<uint32_t>(rate, 4000u, 48000u));
    bw.balance     = static_cast<uint8_t>(bal);
    bw.modes       = looped ? 0x05u : 0x01u;
    if (isDrum) {
        bw.releaseRate = 0x3Fu;
    } else {
        double relSec = std::pow(2.0, static_cast<double>(rz.z.releaseVolEnv) / 1200.0);
        bw.releaseRate = secondsToGf1ReleaseRate(relSec);
    }
    bw.loopStart   = looped ? relLpS : 0;
    bw.loopEnd     = looped ? relLpE : bw.pcm.size();
    return true;
}

static bool writePatMulti(const fs::path &path,
                          const std::string &instName,
                          const std::vector<BakedWave> &waves) {
    if (waves.empty()) return false;

    uint32_t totalWaveBytes = 0;
    for (const auto &w : waves) {
        totalWaveBytes += static_cast<uint32_t>(w.pcm.size() * sizeof(int16_t));
    }
    uint32_t layerDataSize = static_cast<uint32_t>(waves.size() * sizeof(PatSample)) + totalWaveBytes;
    uint32_t instDataSize  = static_cast<uint32_t>(sizeof(PatLayer)) + layerDataSize;

    PatHeader hdr{};
    std::memcpy(hdr.header, "GF1PATCH110", 11);
    std::memcpy(hdr.gravis_id, "ID#000002", 9);
    std::snprintf(hdr.description, sizeof(hdr.description), "HX-DOS-X SF2 Baked: %s", instName.c_str());
    hdr.instruments   = 1;
    hdr.voices        = 14;
    hdr.channels      = 0;
    hdr.wave_forms    = static_cast<uint16_t>(waves.size());
    hdr.master_volume = 127;
    hdr.data_size     = totalWaveBytes;

    PatInstrument inst{};
    inst.instrument = 0;
    std::strncpy(inst.instrument_name, instName.c_str(), sizeof(inst.instrument_name) - 1);
    inst.instrument_size = static_cast<int32_t>(instDataSize);
    inst.layers = 1;

    PatLayer layer{};
    layer.layer_duplicate = 0;
    layer.layer = 0;
    layer.layer_size = static_cast<int32_t>(layerDataSize);
    layer.samples = static_cast<int8_t>(waves.size());

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    ofs.write(reinterpret_cast<const char *>(&inst), sizeof(inst));
    ofs.write(reinterpret_cast<const char *>(&layer), sizeof(layer));

    for (const auto &w : waves) {
        PatSample smp{};
        std::memcpy(smp.wave_name, w.waveName.c_str(), std::min<size_t>(w.waveName.size(), sizeof(smp.wave_name) - 1));
        uint32_t wBytes = static_cast<uint32_t>(w.pcm.size() * sizeof(int16_t));
        smp.fractions       = 0;
        smp.wave_size       = static_cast<int32_t>(wBytes);
        smp.start_loop      = static_cast<int32_t>(w.loopStart * sizeof(int16_t));
        smp.end_loop        = static_cast<int32_t>(w.loopEnd * sizeof(int16_t));
        smp.sample_rate     = w.sampleRate;
        smp.low_frequency   = static_cast<int32_t>(w.lowFreqMhz);
        smp.high_frequency  = static_cast<int32_t>(w.highFreqMhz);
        smp.root_frequency  = static_cast<int32_t>(w.rootFreqMhz);
        smp.tune            = 1;
        smp.balance         = w.balance;
        for (int i = 0; i < 6; ++i) {
            smp.envelope_rate[i]   = 63;
            smp.envelope_offset[i] = 240;
        }
        smp.envelope_rate[3] = w.releaseRate;
        smp.modes            = w.modes | ((w.releaseRate != 0x3Fu) ? 0x40u : 0x00u);
        smp.scale_frequency = 60;
        smp.scale_factor    = 1024;

        ofs.write(reinterpret_cast<const char *>(&smp), sizeof(smp));
        ofs.write(reinterpret_cast<const char *>(w.pcm.data()), static_cast<std::streamsize>(wBytes));
    }
    return ofs.good();
}

// Synthesize a minimal valid SF2 2.01 file for automated CI/QEMU testing
static bool makeTestSf2(const fs::path &outPath) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr uint32_t kRate = 22050;
    std::vector<int16_t> smpl;
    std::vector<SfSample> shdr;

    auto addSilence = [&]() {
        smpl.insert(smpl.end(), 46, 0);
    };

    // Sample 0: Looped harmonic piano wave (256 samples, root = C4 = 60 -> 261.63 Hz => ~84.3 samples/cycle;
    // use exact 84 samples/cycle => 22050/84 = 262.5 Hz, root=60)
    {
        uint32_t start = static_cast<uint32_t>(smpl.size());
        uint32_t len = 840; // 10 cycles
        for (uint32_t i = 0; i < len; ++i) {
            double ph = 2.0 * kPi * static_cast<double>(i) / 84.0;
            double v = 0.60 * std::sin(ph) + 0.25 * std::sin(2.0 * ph) + 0.10 * std::sin(3.0 * ph);
            smpl.push_back(static_cast<int16_t>(std::lround(v * 24000.0)));
        }
        uint32_t end = static_cast<uint32_t>(smpl.size());
        addSilence();
        SfSample s{};
        std::strncpy(s.achSampleName, "TestPiano", 19);
        s.dwStart = start;
        s.dwEnd = end;
        s.dwStartloop = start;
        s.dwEndloop = end;
        s.dwSampleRate = kRate;
        s.byOriginalKey = 60;
        s.chCorrection = 0;
        s.wSampleLink = 0;
        s.sfSampleType = 1; // mono
        shdr.push_back(s);
    }

    // Sample 1 & 2: Stereo L/R linked strings wave (sample 1 = Left type 4, sample 2 = Right type 2)
    {
        uint32_t startL = static_cast<uint32_t>(smpl.size());
        uint32_t len = 1000;
        for (uint32_t i = 0; i < len; ++i) {
            double ph = 2.0 * kPi * static_cast<double>(i) / 50.0; // 441 Hz
            smpl.push_back(static_cast<int16_t>(std::lround(std::sin(ph) * 18000.0)));
        }
        uint32_t endL = static_cast<uint32_t>(smpl.size());
        addSilence();

        uint32_t startR = static_cast<uint32_t>(smpl.size());
        for (uint32_t i = 0; i < len; ++i) {
            double ph = 2.0 * kPi * static_cast<double>(i) / 50.0;
            smpl.push_back(static_cast<int16_t>(std::lround((0.8 * std::sin(ph) + 0.2 * std::cos(ph)) * 18000.0)));
        }
        uint32_t endR = static_cast<uint32_t>(smpl.size());
        addSilence();

        SfSample sL{};
        std::strncpy(sL.achSampleName, "StrL", 19);
        sL.dwStart = startL; sL.dwEnd = endL; sL.dwStartloop = startL; sL.dwEndloop = endL;
        sL.dwSampleRate = kRate; sL.byOriginalKey = 69; sL.wSampleLink = 2; sL.sfSampleType = 4; // left
        shdr.push_back(sL);

        SfSample sR{};
        std::strncpy(sR.achSampleName, "StrR", 19);
        sR.dwStart = startR; sR.dwEnd = endR; sR.dwStartloop = startR; sR.dwEndloop = endR;
        sR.dwSampleRate = kRate; sR.byOriginalKey = 69; sR.wSampleLink = 1; sR.sfSampleType = 2; // right
        shdr.push_back(sR);
    }

    // Sample 3: One-shot kick drum (Bank 128 Preset 0, Note 36)
    {
        uint32_t start = static_cast<uint32_t>(smpl.size());
        uint32_t len = 2205; // 100 ms
        double phase = 0.0;
        for (uint32_t i = 0; i < len; ++i) {
            double t = static_cast<double>(i) / static_cast<double>(len);
            double freq = 140.0 * (1.0 - t) + 45.0 * t;
            phase += 2.0 * kPi * freq / static_cast<double>(kRate);
            double env = std::exp(-t * 5.0);
            smpl.push_back(static_cast<int16_t>(std::lround(std::sin(phase) * env * 28000.0)));
        }
        uint32_t end = static_cast<uint32_t>(smpl.size());
        addSilence();

        SfSample s{};
        std::strncpy(s.achSampleName, "Kick36", 19);
        s.dwStart = start; s.dwEnd = end; s.dwStartloop = start; s.dwEndloop = end;
        s.dwSampleRate = kRate; s.byOriginalKey = 36; s.wSampleLink = 0; s.sfSampleType = 1;
        shdr.push_back(s);
    }

    // Terminal EOS sample header
    SfSample eos{};
    std::strncpy(eos.achSampleName, "EOS", 19);
    shdr.push_back(eos);

    // Instruments: 0=Piano, 1=Strings, 2=Drums, 3=EOI
    std::vector<SfInst> inst(4);
    std::vector<SfBag> ibag;
    std::vector<SfGenList> igen;

    auto addGen = [](std::vector<SfGenList> &v, uint16_t op, uint16_t val) {
        SfGenList g{}; g.sfGenOper = op; g.genAmount = val; v.push_back(g);
    };

    // Inst 0: Piano (key 0..127, sample 0, looped)
    std::strncpy(inst[0].achInstName, "TestPiano", 19);
    inst[0].wInstBagNdx = static_cast<uint16_t>(ibag.size());
    ibag.push_back({static_cast<uint16_t>(igen.size()), 0});
    addGen(igen, GEN_KEY_RANGE, 0u | (127u << 8));
    addGen(igen, GEN_SAMPLE_MODES, 1u);
    addGen(igen, GEN_SAMPLE_ID, 0u);

    // Inst 1: Strings (key 0..127, stereo L=1 / R=2, looped)
    std::strncpy(inst[1].achInstName, "TestStrings", 19);
    inst[1].wInstBagNdx = static_cast<uint16_t>(ibag.size());
    ibag.push_back({static_cast<uint16_t>(igen.size()), 0});
    addGen(igen, GEN_KEY_RANGE, 0u | (127u << 8));
    addGen(igen, GEN_SAMPLE_MODES, 1u);
    addGen(igen, GEN_SAMPLE_ID, 1u);
    ibag.push_back({static_cast<uint16_t>(igen.size()), 0});
    addGen(igen, GEN_KEY_RANGE, 0u | (127u << 8));
    addGen(igen, GEN_SAMPLE_MODES, 1u);
    addGen(igen, GEN_SAMPLE_ID, 2u);

    // Inst 2: Drum kit (key 36..36, sample 3, one-shot)
    std::strncpy(inst[2].achInstName, "TestDrums", 19);
    inst[2].wInstBagNdx = static_cast<uint16_t>(ibag.size());
    ibag.push_back({static_cast<uint16_t>(igen.size()), 0});
    addGen(igen, GEN_KEY_RANGE, 36u | (36u << 8));
    addGen(igen, GEN_SAMPLE_MODES, 0u);
    addGen(igen, GEN_SAMPLE_ID, 3u);

    // EOI
    std::strncpy(inst[3].achInstName, "EOI", 19);
    inst[3].wInstBagNdx = static_cast<uint16_t>(ibag.size());
    ibag.push_back({static_cast<uint16_t>(igen.size()), 0});

    // Presets: Bank 0 Prog 0, Bank 0 Prog 48, Bank 128 Prog 0, EOP
    std::vector<SfPresetHeader> phdr(4);
    std::vector<SfBag> pbag;
    std::vector<SfGenList> pgen;

    std::strncpy(phdr[0].achPresetName, "Piano", 19);
    phdr[0].wPreset = 0; phdr[0].wBank = 0; phdr[0].wPresetBagNdx = static_cast<uint16_t>(pbag.size());
    pbag.push_back({static_cast<uint16_t>(pgen.size()), 0});
    addGen(pgen, GEN_INSTRUMENT, 0u);

    std::strncpy(phdr[1].achPresetName, "Strings", 19);
    phdr[1].wPreset = 48; phdr[1].wBank = 0; phdr[1].wPresetBagNdx = static_cast<uint16_t>(pbag.size());
    pbag.push_back({static_cast<uint16_t>(pgen.size()), 0});
    addGen(pgen, GEN_INSTRUMENT, 1u);

    std::strncpy(phdr[2].achPresetName, "Standard Kit", 19);
    phdr[2].wPreset = 0; phdr[2].wBank = 128; phdr[2].wPresetBagNdx = static_cast<uint16_t>(pbag.size());
    pbag.push_back({static_cast<uint16_t>(pgen.size()), 0});
    addGen(pgen, GEN_INSTRUMENT, 2u);

    std::strncpy(phdr[3].achPresetName, "EOP", 19);
    phdr[3].wPresetBagNdx = static_cast<uint16_t>(pbag.size());
    pbag.push_back({static_cast<uint16_t>(pgen.size()), 0});

    std::vector<uint8_t> info;
    const char *ifil = "\x02\x00\x01\x00";
    appendChunk(info, "ifil", ifil, 4);
    const char *isng = "EMU8000\0";
    appendChunk(info, "isng", isng, 8);
    const char *inam = "HX-DOS-X Test GM\0\0";
    appendChunk(info, "INAM", inam, 18);

    std::vector<uint8_t> sdta;
    appendChunk(sdta, "smpl", smpl.data(), smpl.size() * sizeof(int16_t));

    std::vector<uint8_t> pdta;
    appendChunk(pdta, "phdr", phdr.data(), phdr.size() * sizeof(SfPresetHeader));
    appendChunk(pdta, "pbag", pbag.data(), pbag.size() * sizeof(SfBag));
    appendChunk(pdta, "pmod", "\0\0\0\0\0\0\0\0\0\0", 10);
    appendChunk(pdta, "pgen", pgen.data(), pgen.size() * sizeof(SfGenList));
    appendChunk(pdta, "inst", inst.data(), inst.size() * sizeof(SfInst));
    appendChunk(pdta, "ibag", ibag.data(), ibag.size() * sizeof(SfBag));
    appendChunk(pdta, "imod", "\0\0\0\0\0\0\0\0\0\0", 10);
    appendChunk(pdta, "igen", igen.data(), igen.size() * sizeof(SfGenList));
    appendChunk(pdta, "shdr", shdr.data(), shdr.size() * sizeof(SfSample));

    std::vector<uint8_t> body;
    appendList(body, "INFO", info);
    appendList(body, "sdta", sdta);
    appendList(body, "pdta", pdta);

    std::vector<uint8_t> file;
    appendFourCC(file, "RIFF");
    appendU32(file, static_cast<uint32_t>(4u + body.size()));
    appendFourCC(file, "sfbk");
    file.insert(file.end(), body.begin(), body.end());

    if (outPath.has_parent_path()) fs::create_directories(outPath.parent_path());
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char *>(file.data()), static_cast<std::streamsize>(file.size()));
    return ofs.good();
}

int main(int argc, char **argv) {
    if (argc == 3 && std::strcmp(argv[1], "--make-test-sf2") == 0) {
        if (!makeTestSf2(argv[2])) {
            std::fprintf(stderr, "ERROR: failed writing test SF2 %s\n", argv[2]);
            return 1;
        }
        std::printf("Generated synthetic SF2 2.01 test bank: %s\n", argv[2]);
        return 0;
    }

    if (argc < 3) {
        std::fprintf(stderr,
            "Usage:\n"
            "  %s <input.sf2> <out_dir> [--max-bytes 32000] [--max-rate 22050] [--max-splits 2]\n"
            "  %s --make-test-sf2 <out.sf2>\n",
            argv[0], argv[0]);
        return 1;
    }

    fs::path inSf2 = argv[1];
    fs::path outDir = argv[2];
    size_t maxBytes = 32000;
    uint32_t maxRate = 22050;
    size_t maxSplits = 2;

    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--max-bytes") == 0 && i + 1 < argc) {
            maxBytes = static_cast<size_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--max-rate") == 0 && i + 1 < argc) {
            maxRate = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--max-splits") == 0 && i + 1 < argc) {
            maxSplits = static_cast<size_t>(std::strtoul(argv[++i], nullptr, 10));
        }
    }
    maxBytes = std::clamp<size_t>(maxBytes, 1024, 65536);
    maxRate = std::clamp<uint32_t>(maxRate, 4000, 48000);
    maxSplits = std::clamp<size_t>(maxSplits, 1, 4);
    const size_t maxSamples = maxBytes / sizeof(int16_t);

    Sf2Bank bank;
    if (!loadSf2(inSf2, bank)) return 1;
    fs::create_directories(outDir);

    std::printf("Loaded SF2: \"%s\" (samples=%zu, presets=%zu)\n",
                bank.name.c_str(), bank.smpl.size(), bank.phdr.size() - 1);

    std::map<int, std::string> melCfg;
    std::map<int, std::string> drumCfg;
    uint64_t totalBytes = 0;

    // 1. Bank 0 Melodic presets (G000.PAT .. G127.PAT)
    for (size_t pi = 0; pi + 1 < bank.phdr.size(); ++pi) {
        const auto &ph = bank.phdr[pi];
        if (ph.wBank != 0u || ph.wPreset > 127u) continue;
        if (melCfg.count(ph.wPreset)) continue;

        auto zones = resolvePresetZones(bank, pi);
        if (zones.empty()) continue;

        // Pick zones targeting musical registers (never keyboard endpoints D1/C8!)
        std::vector<int> targets;
        if (maxSplits == 1)      targets = { 60 };
        else if (maxSplits == 2) targets = { 52, 67 };
        else if (maxSplits == 3) targets = { 48, 60, 72 };
        else                     targets = { 43, 55, 67, 79 };

        struct ZoneKey {
            int sampleIdx, origKey, coarseTune, fineTune;
            bool operator<(const ZoneKey &o) const {
                if (sampleIdx != o.sampleIdx) return sampleIdx < o.sampleIdx;
                if (origKey != o.origKey) return origKey < o.origKey;
                if (coarseTune != o.coarseTune) return coarseTune < o.coarseTune;
                return fineTune < o.fineTune;
            }
        };

        std::vector<ResolvedZone> picked;
        std::set<ZoneKey> used;
        for (int tk : targets) {
            const ResolvedZone *best = nullptr;
            int64_t bestScore = INT64_MAX;
            for (const auto &rz : zones) {
                const auto &sh = bank.shdr[static_cast<size_t>(rz.sampleIdx)];
                int origKey = (rz.z.overridingRoot >= 0) ? rz.z.overridingRoot : static_cast<int>(sh.byOriginalKey);
                if (origKey > 127) origKey = 60;

                int64_t score = 0;
                // Strongly prefer zones covering normal musical velocity (vel=100)
                if (!(rz.z.velLo <= 100 && 100 <= rz.z.velHi)) score += 1000000;
                // Strongly prefer fundamental pitch over harmonic octave layers
                if (rz.z.coarseTune != 0) score += 500000;
                // Prefer target key inside [keyLo, keyHi]
                if (tk < rz.z.keyLo) score += 10000 + static_cast<int64_t>(rz.z.keyLo - tk) * 100;
                else if (tk > rz.z.keyHi) score += 10000 + static_cast<int64_t>(tk - rz.z.keyHi) * 100;
                // Minimize pitch-shift distance from original root key to target key
                score += static_cast<int64_t>(std::abs(origKey - tk)) * 50;
                // Break ties by lowest attenuation (loudest primary layer)
                score += static_cast<int64_t>(std::max(0, rz.z.initAtten));

                if (score < bestScore) {
                    bestScore = score;
                    best = &rz;
                }
            }
            if (best) {
                const auto &sh = bank.shdr[static_cast<size_t>(best->sampleIdx)];
                int origKey = (best->z.overridingRoot >= 0) ? best->z.overridingRoot : static_cast<int>(sh.byOriginalKey);
                ZoneKey zk{ best->sampleIdx, origKey, best->z.coarseTune, best->z.fineTune };
                if (!used.count(zk)) {
                    used.insert(zk);
                    picked.push_back(*best);
                }
            }
        }

        std::vector<BakedWave> waves;
        for (const auto &rz : picked) {
            BakedWave bw;
            if (bakeZoneWave(bank, rz, false, 60, maxSamples, maxRate, bw)) {
                waves.push_back(std::move(bw));
            }
        }
        if (waves.empty()) continue;

        // Sort ascending by computed rootFreqMhz and set monotonic geometric-midpoint boundaries
        std::sort(waves.begin(), waves.end(), [](const BakedWave &a, const BakedWave &b) {
            return a.rootFreqMhz < b.rootFreqMhz;
        });
        for (size_t k = 0; k < waves.size(); ++k) {
            waves[k].lowFreqMhz = (k == 0) ? 0u
                : static_cast<uint32_t>(std::llround(std::sqrt(
                      static_cast<double>(waves[k - 1].rootFreqMhz) *
                      static_cast<double>(waves[k].rootFreqMhz)))) + 1u;
            waves[k].highFreqMhz = (k + 1 == waves.size()) ? 20000000u
                : static_cast<uint32_t>(std::llround(std::sqrt(
                      static_cast<double>(waves[k].rootFreqMhz) *
                      static_cast<double>(waves[k + 1].rootFreqMhz))));
            if (waves[k].highFreqMhz < waves[k].lowFreqMhz) {
                waves[k].highFreqMhz = waves[k].lowFreqMhz;
            }
        }

        char fname[16];
        std::snprintf(fname, sizeof(fname), "G%03u.PAT", ph.wPreset);
        std::string pname = cleanName(ph.achPresetName, 20);
        if (pname.empty()) pname = fname;

        if (writePatMulti(outDir / fname, pname, waves)) {
            melCfg[ph.wPreset] = std::string(fname).substr(0, 4);
            for (const auto &w : waves) totalBytes += w.pcm.size() * sizeof(int16_t);
        }
    }

    // 2. Bank 128 Preset 0 Percussion (D027.PAT .. D087.PAT)
    for (size_t pi = 0; pi + 1 < bank.phdr.size(); ++pi) {
        const auto &ph = bank.phdr[pi];
        if (ph.wBank != 128u || ph.wPreset != 0u) continue;

        auto zones = resolvePresetZones(bank, pi);
        for (int note = 27; note <= 87; ++note) {
            if (drumCfg.count(note)) continue;
            const ResolvedZone *best = nullptr;
            for (const auto &rz : zones) {
                if (note >= rz.z.keyLo && note <= rz.z.keyHi) {
                    if (!best || rz.z.velHi > best->z.velHi) best = &rz;
                }
            }
            if (!best) continue;

            BakedWave bw;
            if (!bakeZoneWave(bank, *best, true, note, maxSamples, maxRate, bw)) continue;
            bw.lowFreqMhz = 0u;
            bw.highFreqMhz = 20000000u;

            char fname[16];
            std::snprintf(fname, sizeof(fname), "D%03d.PAT", note);
            char dname[24];
            std::snprintf(dname, sizeof(dname), "Drum %d", note);
            std::vector<BakedWave> one;
            one.push_back(std::move(bw));
            if (writePatMulti(outDir / fname, dname, one)) {
                drumCfg[note] = std::string(fname).substr(0, 4);
                totalBytes += one[0].pcm.size() * sizeof(int16_t);
            }
        }
        break;
    }

    fs::path cfgPath = outDir / "GM.CFG";
    std::ofstream cfg(cfgPath, std::ios::trunc);
    if (!cfg) {
        std::fprintf(stderr, "ERROR: cannot write %s\n", cfgPath.string().c_str());
        return 1;
    }
    cfg << "# HX-DOS-X Open-Source GM GF1 Patch Bank (8.3 FAT compatible)\n";
    cfg << "bank 0\n";
    for (const auto &kv : melCfg) {
        cfg << kv.first << " " << kv.second << "\n";
    }
    cfg << "drumset 0\n";
    for (const auto &kv : drumCfg) {
        cfg << kv.first << " " << kv.second << "\n";
    }
    cfg.close();

    std::printf("Baked %zu melodic + %zu drum patches (%.2f MB PCM) -> %s\n",
                melCfg.size(), drumCfg.size(),
                static_cast<double>(totalBytes) / (1024.0 * 1024.0),
                outDir.string().c_str());
    return (!melCfg.empty() || !drumCfg.empty()) ? 0 : 1;
}
