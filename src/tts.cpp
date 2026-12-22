#include "abel/tts.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace abel {
namespace {

constexpr float kPi = 3.14159265358979323846F;
constexpr float kUniversalR = 8.314462618F;
constexpr float kMolarMassDryAir = 28.965F;     // g/mol
constexpr float kMolarMassWater = 18.015F;      // g/mol
constexpr float kMolarMassHelium = 4.0026F;     // g/mol
constexpr float kRefSoundSpeed = 344.2F;        // m/s at 22 C
constexpr float kRefViscosity = 1.825e-5F;      // Pa*s
constexpr std::size_t kMaxSpeechSeconds = 5U * 60U;

// Unity-DC-gain Klatt-style cascade all-pole resonator.
// Replaces the legacy parallel bandpass bank that let F1 drown out F2/F3.
struct AllPoleResonator {
    float a = 1.0F;
    float b = 0.0F;
    float c = 0.0F;
    float y1 = 0.0F;
    float y2 = 0.0F;

    void tune(const float frequency_hz, const float bandwidth_hz, const float sample_rate) {
        const float f = std::clamp(frequency_hz, 60.0F, sample_rate * 0.44F);
        const float bw = std::clamp(bandwidth_hz, 25.0F, sample_rate * 0.25F);
        const float r = std::exp(-kPi * bw / sample_rate);
        c = -(r * r);
        b = 2.0F * r * std::cos(2.0F * kPi * f / sample_rate);
        a = 1.0F - b - c;
    }

    float process(const float x) {
        const float y = a * x + b * y1 + c * y2;
        y2 = y1;
        y1 = y;
        return y;
    }
};

// Dedicated bandpass resonator for constriction frication noise and plosive bursts.
struct BandpassResonator {
    float b0 = 0.0F;
    float a1 = 0.0F;
    float a2 = 0.0F;
    float x1 = 0.0F;
    float x2 = 0.0F;
    float y1 = 0.0F;
    float y2 = 0.0F;

    void tune(const float frequency_hz, const float bandwidth_hz, const float sample_rate) {
        const float f = std::clamp(frequency_hz, 100.0F, sample_rate * 0.45F);
        const float bw = std::clamp(bandwidth_hz, 60.0F, sample_rate * 0.30F);
        const float r = std::exp(-kPi * bw / sample_rate);
        a1 = -2.0F * r * std::cos(2.0F * kPi * f / sample_rate);
        a2 = r * r;
        b0 = 1.0F - r;
    }

    float process(const float x) {
        const float y = b0 * (x - x2) - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

// Liljencrants-Fant inspired asymmetric glottal pulse with sharper closing slope.
float glottal_flow(const float phase, const float open_quotient) {
    const float oq = std::clamp(open_quotient, 0.35F, 0.78F);
    const float return_q = std::min(0.18F, 0.96F - oq);
    if (phase < oq) {
        const float x = phase / oq;
        return 0.5F * (1.0F - std::cos(kPi * std::pow(x, 0.82F)));
    }
    if (phase < oq + return_q) {
        const float x = (phase - oq) / return_q;
        const float closing = std::cos(0.5F * kPi * x);
        return closing * closing;
    }
    return 0.0F;
}

struct PhonemeSpec {
    PhonemeKind kind;
    float duration;
    std::array<float, 3> f;
    std::array<float, 3> ef;
    std::array<float, 3> bw;
    std::array<float, 2> fric_hz;
    std::array<float, 2> fric_bw;
    float fric_gain;
    float locus_f2;
    bool voiced;
};

const std::unordered_map<std::string, PhonemeSpec>& phoneme_table() {
    static const std::unordered_map<std::string, PhonemeSpec> table{
        // Pure vowels (tuned for crisp robotic clarity)
        {"AA", {PhonemeKind::vowel, 0.125F, {730,1120,2480}, {730,1120,2480}, {75,95,130}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"AE", {PhonemeKind::vowel, 0.120F, {680,1740,2420}, {680,1740,2420}, {75,100,140}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"AH", {PhonemeKind::vowel, 0.095F, {540,1240,2450}, {540,1240,2450}, {70,95,135}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"AO", {PhonemeKind::vowel, 0.125F, {560,860,2420},  {560,860,2420},  {70,90,130}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"EH", {PhonemeKind::vowel, 0.105F, {530,1850,2500}, {530,1850,2500}, {68,95,140}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"ER", {PhonemeKind::vowel, 0.120F, {480,1350,1640}, {480,1350,1640}, {68,95,110}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"IH", {PhonemeKind::vowel, 0.092F, {400,1990,2560}, {400,1990,2560}, {62,95,145}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"IY", {PhonemeKind::vowel, 0.125F, {290,2290,3000}, {290,2290,3000}, {55,95,155}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"UH", {PhonemeKind::vowel, 0.095F, {440,1020,2260}, {440,1020,2260}, {65,90,130}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"UW", {PhonemeKind::vowel, 0.125F, {310,860,2250},  {310,860,2250},  {58,85,130}, {0,0}, {200,200}, 0.0F, -1.0F, true}},

        // True gliding diphthongs
        {"AW", {PhonemeKind::diphthong, 0.155F, {710,1180,2450}, {390,820,2300},  {70,95,135}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"AY", {PhonemeKind::diphthong, 0.155F, {720,1180,2500}, {320,2220,2900}, {70,95,140}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"EY", {PhonemeKind::diphthong, 0.140F, {520,1860,2520}, {330,2250,2880}, {65,95,145}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"OW", {PhonemeKind::diphthong, 0.140F, {530,960,2400},  {340,720,2280},  {65,90,135}, {0,0}, {200,200}, 0.0F, -1.0F, true}},
        {"OY", {PhonemeKind::diphthong, 0.155F, {560,860,2420},  {330,2180,2820}, {68,92,140}, {0,0}, {200,200}, 0.0F, -1.0F, true}},

        // Nasals
        {"M",  {PhonemeKind::nasal, 0.080F, {260,980,2200},  {260,980,2200},  {55,180,240}, {0,0}, {200,200}, 0.0F, 820.0F, true}},
        {"N",  {PhonemeKind::nasal, 0.075F, {270,1580,2550}, {270,1580,2550}, {55,190,250}, {0,0}, {200,200}, 0.0F, 1750.0F, true}},
        {"NG", {PhonemeKind::nasal, 0.085F, {270,1950,2600}, {270,1950,2600}, {55,210,260}, {0,0}, {200,200}, 0.0F, 2000.0F, true}},

        // Liquids & glides
        {"L",  {PhonemeKind::liquid, 0.078F, {380,1050,2850}, {380,1050,2850}, {68,110,165}, {0,0}, {200,200}, 0.0F, 1150.0F, true}},
        {"R",  {PhonemeKind::liquid, 0.082F, {420,1260,1590}, {420,1260,1590}, {68,100,105}, {0,0}, {200,200}, 0.0F, 1300.0F, true}},
        {"W",  {PhonemeKind::liquid, 0.074F, {300,680,2220},  {300,680,2220},  {62,90,140},  {0,0}, {200,200}, 0.0F, 680.0F, true}},
        {"Y",  {PhonemeKind::liquid, 0.072F, {290,2280,3050}, {290,2280,3050}, {60,95,150},  {0,0}, {200,200}, 0.0F, 2250.0F, true}},

        // Unvoiced fricatives (true constriction frequency bands!)
        {"S",  {PhonemeKind::fricative, 0.095F, {320,1750,2600}, {320,1750,2600}, {90,160,200},  {4900,7100}, {1100,1400}, 0.92F, 1750.0F, false}},
        {"SH", {PhonemeKind::fricative, 0.105F, {320,1950,2600}, {320,1950,2600}, {90,160,200},  {2550,3650}, {750,950},   0.98F, 2050.0F, false}},
        {"F",  {PhonemeKind::fricative, 0.088F, {340,1200,2450}, {340,1200,2450}, {100,170,220}, {2600,5800}, {1800,2400}, 0.42F, 900.0F, false}},
        {"TH", {PhonemeKind::fricative, 0.086F, {340,1500,2500}, {340,1500,2500}, {100,170,220}, {2200,5200}, {1700,2400}, 0.36F, 1550.0F, false}},
        {"HH", {PhonemeKind::aspiration,0.068F, {500,1500,2500}, {500,1500,2500}, {110,150,200}, {1400,3200}, {1200,1800}, 0.25F, -1.0F, false}},

        // Voiced fricatives
        {"Z",  {PhonemeKind::voiced_fric, 0.086F, {300,1700,2550}, {300,1700,2550}, {80,140,180}, {4600,6700}, {1100,1400}, 0.62F, 1750.0F, true}},
        {"ZH", {PhonemeKind::voiced_fric, 0.088F, {300,1920,2550}, {300,1920,2550}, {80,140,180}, {2450,3550}, {750,950},   0.65F, 2000.0F, true}},
        {"V",  {PhonemeKind::voiced_fric, 0.080F, {310,1180,2450}, {310,1180,2450}, {85,150,200}, {2400,5400}, {1600,2200}, 0.28F, 900.0F, true}},
        {"DH", {PhonemeKind::voiced_fric, 0.068F, {310,1480,2500}, {310,1480,2500}, {85,150,200}, {2100,4800}, {1500,2000}, 0.24F, 1550.0F, true}},

        // Affricates
        {"CH", {PhonemeKind::affricate, 0.105F, {300,1950,2600}, {300,1950,2600}, {90,160,200}, {2750,4050}, {850,1100}, 1.05F, 2050.0F, false}},
        {"JH", {PhonemeKind::affricate, 0.098F, {290,1920,2580}, {290,1920,2580}, {85,150,190}, {2550,3750}, {850,1100}, 0.72F, 2000.0F, true}},

        // Plosives (true stop closure + tuned burst + VOT aspiration)
        {"P",  {PhonemeKind::plosive, 0.072F, {280,850,2250},  {280,850,2250},  {85,160,210}, {620,1450},  {600,950},   0.75F, 750.0F, false}},
        {"B",  {PhonemeKind::plosive, 0.068F, {240,850,2250},  {240,850,2250},  {75,150,200}, {580,1280},  {550,900},   0.50F, 750.0F, true}},
        {"T",  {PhonemeKind::plosive, 0.068F, {300,1750,2600}, {300,1750,2600}, {85,160,210}, {3200,5100}, {1100,1500}, 0.88F, 1800.0F, false}},
        {"D",  {PhonemeKind::plosive, 0.062F, {250,1750,2600}, {250,1750,2600}, {75,150,200}, {2850,4600}, {1000,1400}, 0.56F, 1800.0F, true}},
        {"K",  {PhonemeKind::plosive, 0.076F, {300,1900,2400}, {300,1900,2400}, {85,160,210}, {1750,2900}, {700,1100},  0.86F, 2050.0F, false}},
        {"G",  {PhonemeKind::plosive, 0.070F, {250,1850,2400}, {250,1850,2400}, {75,150,200}, {1650,2650}, {650,1000},  0.54F, 2000.0F, true}}
    };
    return table;
}

Phoneme make_phoneme_from_code(
    const std::string_view raw_code,
    const std::string& word,
    const std::string& source) {
    std::string code;
    code.reserve(raw_code.size());
    for (const unsigned char ch : raw_code) {
        code.push_back(static_cast<char>(std::toupper(ch)));
    }
    int stress = 0;
    if (!code.empty() && (code.back() == '0' || code.back() == '1' || code.back() == '2')) {
        stress = code.back() - '0';
        code.pop_back();
    }
    const auto& table = phoneme_table();
    const auto it = table.find(code);
    const PhonemeSpec& spec = (it != table.end()) ? it->second : table.at("AH");
    Phoneme p;
    p.symbol = code;
    p.word = word;
    p.kind = spec.kind;
    p.duration_seconds = spec.duration;
    p.formants_hz = spec.f;
    p.end_formants_hz = spec.ef;
    p.bandwidths_hz = spec.bw;
    p.frication_hz = spec.fric_hz;
    p.frication_bw_hz = spec.fric_bw;
    p.frication_gain = spec.fric_gain;
    p.locus_f2_hz = spec.locus_f2;
    p.voiced = spec.voiced;
    p.stress = stress;
    p.pitch_scale = 1.0F;
    p.source = source;
    return p;
}

Phoneme make_pause(std::string symbol, const float duration) {
    Phoneme p;
    p.symbol = std::move(symbol);
    p.kind = PhonemeKind::silence;
    p.duration_seconds = duration;
    p.source = "pause";
    return p;
}

// Expanded dictionary covering common English, ABEL terms, contractions & classic tongue twisters.
const std::unordered_map<std::string, std::vector<std::string>>& dictionary() {
    static const std::unordered_map<std::string, std::vector<std::string>> dict{
        {"a", {"AH0"}}, {"abel", {"EY1","B","AH0","L"}}, {"abigail", {"AE1","B","IH0","G","EY2","L"}},
        {"about", {"AH0","B","AW1","T"}}, {"acoustic", {"AH0","K","UW1","S","T","IH0","K"}},
        {"airflow", {"EH1","R","F","L","OW2"}}, {"all", {"AO1","L"}}, {"and", {"AE0","N","D"}},
        {"are", {"AA1","R"}}, {"audio", {"AO1","D","IY0","OW2"}}, {"back", {"B","AE1","K"}},
        {"background", {"B","AE1","K","G","R","AW2","N","D"}}, {"be", {"B","IY1"}},
        {"bear", {"B","EH1","R"}}, {"betty", {"B","EH1","T","IY0"}}, {"bitter", {"B","IH1","T","ER0"}},
        {"black", {"B","L","AE1","K"}}, {"boat", {"B","OW1","T"}}, {"botter", {"B","AA1","T","ER0"}},
        {"bought", {"B","AO1","T"}}, {"brown", {"B","R","AW1","N"}}, {"but", {"B","AH1","T"}},
        {"butter", {"B","AH1","T","ER0"}}, {"by", {"B","AY1"}}, {"can", {"K","AE1","N"}},
        {"can't", {"K","AE1","N","T"}}, {"chuck", {"CH","AH1","K"}}, {"clear", {"K","L","IH1","R"}},
        {"code", {"K","OW1","D"}}, {"coffee", {"K","AO1","F","IY0"}}, {"copper", {"K","AA1","P","ER0"}},
        {"could", {"K","UH1","D"}}, {"day", {"D","EY1"}}, {"do", {"D","UW1"}},
        {"don't", {"D","OW1","N","T"}}, {"for", {"F","AO1","R"}}, {"fuzzy", {"F","AH1","Z","IY0"}},
        {"good", {"G","UH1","D"}}, {"had", {"HH","AE1","D"}}, {"hair", {"HH","EH1","R"}},
        {"have", {"HH","AE1","V"}}, {"he", {"HH","IY1"}}, {"hear", {"HH","IH1","R"}},
        {"helium", {"HH","IY1","L","IY0","AH0","M"}}, {"hello", {"HH","AH0","L","OW1"}},
        {"help", {"HH","EH1","L","P"}}, {"how", {"HH","AW1"}}, {"i", {"AY1"}},
        {"i'm", {"AY1","M"}}, {"if", {"IH1","F"}}, {"irish", {"AY1","R","IH0","SH"}},
        {"is", {"IH1","Z"}}, {"it", {"IH1","T"}}, {"it's", {"IH1","T","S"}},
        {"know", {"N","OW1"}}, {"like", {"L","AY1","K"}}, {"lorry", {"L","AO1","R","IY0"}},
        {"make", {"M","EY1","K"}}, {"my", {"M","AY1"}}, {"name", {"N","EY1","M"}},
        {"need", {"N","IY1","D"}}, {"new", {"N","UW1"}}, {"no", {"N","OW1"}},
        {"not", {"N","AA1","T"}}, {"of", {"AH0","V"}}, {"one", {"W","AH1","N"}},
        {"peck", {"P","EH1","K"}}, {"pepper", {"P","EH1","P","ER0"}},
        {"peppers", {"P","EH1","P","ER0","Z"}}, {"perfection", {"P","ER0","F","EH1","K","SH","AH0","N"}},
        {"peter", {"P","IY1","T","ER0"}}, {"physical", {"F","IH1","Z","IH0","K","AH0","L"}},
        {"picked", {"P","IH1","K","T"}}, {"pickled", {"P","IH1","K","AH0","L","D"}},
        {"piper", {"P","AY1","P","ER0"}}, {"please", {"P","L","IY1","Z"}},
        {"pot", {"P","AA1","T"}}, {"proper", {"P","R","AA1","P","ER0"}},
        {"ragged", {"R","AE1","G","IH0","D"}}, {"ran", {"R","AE1","N"}},
        {"rascal", {"R","AE1","S","K","AH0","L"}}, {"real", {"R","IY1","L"}},
        {"red", {"R","EH1","D"}}, {"robot", {"R","OW1","B","AA2","T"}},
        {"robotic", {"R","OW0","B","AA1","T","IH0","K"}}, {"rock", {"R","AA1","K"}},
        {"round", {"R","AW1","N","D"}}, {"rugged", {"R","AH1","G","IH0","D"}},
        {"said", {"S","EH1","D"}}, {"say", {"S","EY1"}}, {"seashells", {"S","IY1","SH","EH2","L","Z"}},
        {"seashore", {"S","IY1","SH","AO2","R"}}, {"seaward", {"S","IY1","W","ER0","D"}},
        {"see", {"S","IY1"}}, {"sells", {"S","EH1","L","Z"}}, {"she", {"SH","IY1"}},
        {"six", {"S","IH1","K","S"}}, {"slid", {"S","L","IH1","D"}},
        {"slippery", {"S","L","IH1","P","ER0","IY0"}}, {"slowly", {"S","L","OW1","L","IY0"}},
        {"snails", {"S","N","EY1","L","Z"}}, {"some", {"S","AH1","M"}},
        {"sound", {"S","AW1","N","D"}}, {"speaking", {"S","P","IY1","K","IH0","NG"}},
        {"speech", {"S","P","IY1","CH"}}, {"swiss", {"S","W","IH1","S"}},
        {"synthesizer", {"S","IH1","N","TH","AH0","S","AY2","Z","ER0"}},
        {"talking", {"T","AO1","K","IH0","NG"}}, {"test", {"T","EH1","S","T"}},
        {"text", {"T","EH1","K","S","T"}}, {"thank", {"TH","AE1","NG","K"}},
        {"thanks", {"TH","AE1","NG","K","S"}}, {"that", {"DH","AE1","T"}},
        {"the", {"DH","AH0"}}, {"there", {"DH","EH1","R"}}, {"this", {"DH","IH1","S"}},
        {"to", {"T","UW1"}}, {"tongue", {"T","AH1","NG"}}, {"toy", {"T","OY1"}},
        {"twister", {"T","W","IH1","S","T","ER0"}}, {"twisters", {"T","W","IH1","S","T","ER0","Z"}},
        {"two", {"T","UW1"}}, {"unique", {"Y","UW0","N","IY1","K"}}, {"voice", {"V","OY1","S"}},
        {"was", {"W","AA1","Z"}}, {"we", {"W","IY1"}}, {"what", {"W","AH1","T"}},
        {"where", {"W","EH1","R"}}, {"with", {"W","IH1","DH"}}, {"wood", {"W","UH1","D"}},
        {"woodchuck", {"W","UH1","D","CH","AH2","K"}}, {"world", {"W","ER1","L","D"}},
        {"would", {"W","UH1","D"}}, {"wristwatch", {"R","IH1","S","T","W","AA2","CH"}},
        {"wuzzy", {"W","AH1","Z","IY0"}}, {"yellow", {"Y","EH1","L","OW0"}},
        {"yes", {"Y","EH1","S"}}, {"york", {"Y","AO1","R","K"}}, {"you", {"Y","UW1"}}
    };
    return dict;
}

bool is_vowel_char(const char c) {
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

bool starts_with(const std::string_view sv, const std::string_view prefix) {
    return sv.size() >= prefix.size() && sv.substr(0, prefix.size()) == prefix;
}

std::string int_to_words(int n) {
    static const char* kOnes[] = {"zero","one","two","three","four","five","six","seven","eight","nine",
        "ten","eleven","twelve","thirteen","fourteen","fifteen","sixteen","seventeen","eighteen","nineteen"};
    static const char* kTens[] = {"","","twenty","thirty","forty","fifty","sixty","seventy","eighty","ninety"};
    if (n < 0) return "minus " + int_to_words(-n);
    if (n < 20) return kOnes[n];
    if (n < 100) return std::string(kTens[n / 10]) + (n % 10 ? " " + std::string(kOnes[n % 10]) : "");
    if (n < 1000) return std::string(kOnes[n / 100]) + " hundred" + (n % 100 ? " " + int_to_words(n % 100) : "");
    if (n < 100000) return int_to_words(n / 1000) + " thousand" + (n % 1000 ? " " + int_to_words(n % 1000) : "");
    std::string s = std::to_string(n);
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i > 0) out.push_back(' ');
        out += kOnes[s[i] - '0'];
    }
    return out;
}

std::string expand_numbers(const std::string_view text) {
    std::string out;
    out.reserve(text.size() + 32);
    for (std::size_t i = 0; i < text.size();) {
        if (std::isdigit(static_cast<unsigned char>(text[i])) != 0) {
            std::size_t end = i;
            while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) ++end;
            try {
                const int val = std::stoi(std::string(text.substr(i, end - i)));
                out += int_to_words(val);
            } catch (...) {
                out += text.substr(i, end - i);
            }
            i = end;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

std::vector<std::string> spell_to_phonemes(const std::string_view word) {
    std::vector<std::string> out;
    const std::size_t len = word.size();
    const bool silent_e = len >= 3 && word.back() == 'e' &&
        !starts_with(word.substr(len - 2), "ee") &&
        !starts_with(word.substr(len - 2), "le") &&
        !is_vowel_char(word[len - 2]) &&
        is_vowel_char(word[len - 3]);

    for (std::size_t i = 0; i < len;) {
        const std::string_view rem = word.substr(i);
        const char ch = word[i];
        const char next = (i + 1 < len) ? word[i + 1] : '\0';

        if (rem == "tion" || rem == "sion") { out.insert(out.end(), {"SH","AH0","N"}); break; }
        if (rem == "ture") { out.insert(out.end(), {"CH","ER0"}); break; }
        if (rem == "ious" || rem == "ous") { out.insert(out.end(), {"AH0","S"}); break; }
        if (rem == "ness") { out.insert(out.end(), {"N","EH0","S"}); break; }
        if (rem == "ment") { out.insert(out.end(), {"M","EH0","N","T"}); break; }
        if (rem == "able" || rem == "ible") { out.insert(out.end(), {"AH0","B","AH0","L"}); break; }
        if (rem == "ing" && i >= 2) { out.insert(out.end(), {"IH0","NG"}); break; }
        if (starts_with(rem, "tch")) { out.emplace_back("CH"); i += 3; continue; }
        if (starts_with(rem, "dge")) { out.emplace_back("JH"); i += 3; continue; }
        if (starts_with(rem, "igh")) { out.emplace_back("AY1"); i += 3; continue; }
        if (starts_with(rem, "ear")) { out.insert(out.end(), {"IH1","R"}); i += 3; continue; }
        if (starts_with(rem, "air")) { out.insert(out.end(), {"EH1","R"}); i += 3; continue; }
        if (starts_with(rem, "oor")) { out.insert(out.end(), {"AO1","R"}); i += 3; continue; }

        if (rem == "ed" && i >= 2) {
            const char prev = word[i - 1];
            if (prev == 't' || prev == 'd') out.insert(out.end(), {"IH0","D"});
            else if (prev == 'p' || prev == 'k' || prev == 'f' || prev == 's') out.emplace_back("T");
            else out.emplace_back("D");
            break;
        }
        if (rem == "le" && i >= 1 && !is_vowel_char(word[i - 1])) {
            out.insert(out.end(), {"AH0","L"}); break;
        }
        if (rem == "er" && i >= 2) { out.emplace_back("ER0"); break; }
        if (silent_e && i == len - 1) break;

        if (i == 0 && (starts_with(rem, "kn") || starts_with(rem, "gn"))) { out.emplace_back("N"); i += 2; continue; }
        if (i == 0 && starts_with(rem, "wr")) { out.emplace_back("R"); i += 2; continue; }

        if (starts_with(rem, "sh")) { out.emplace_back("SH"); i += 2; continue; }
        if (starts_with(rem, "ch")) { out.emplace_back("CH"); i += 2; continue; }
        if (starts_with(rem, "th")) { out.emplace_back(i == 0 ? "TH" : "DH"); i += 2; continue; }
        if (starts_with(rem, "wh")) { out.emplace_back("W"); i += 2; continue; }
        if (starts_with(rem, "ph")) { out.emplace_back("F"); i += 2; continue; }
        if (starts_with(rem, "ng")) { out.emplace_back("NG"); i += 2; continue; }
        if (starts_with(rem, "nk")) { out.insert(out.end(), {"NG","K"}); i += 2; continue; }
        if (starts_with(rem, "ck")) { out.emplace_back("K"); i += 2; continue; }
        if (starts_with(rem, "qu")) { out.insert(out.end(), {"K","W"}); i += 2; continue; }
        if (starts_with(rem, "gh")) { i += 2; continue; }

        if (starts_with(rem, "ee") || starts_with(rem, "ea")) { out.emplace_back("IY1"); i += 2; continue; }
        if (starts_with(rem, "oo")) { out.emplace_back("UW1"); i += 2; continue; }
        if (starts_with(rem, "ai") || starts_with(rem, "ay")) { out.emplace_back("EY1"); i += 2; continue; }
        if (starts_with(rem, "oa") || starts_with(rem, "oe")) { out.emplace_back("OW1"); i += 2; continue; }
        if (starts_with(rem, "oi") || starts_with(rem, "oy")) { out.emplace_back("OY1"); i += 2; continue; }
        if (starts_with(rem, "ou") || starts_with(rem, "ow")) {
            out.emplace_back(starts_with(rem, "ow") && i + 2 == len ? "OW0" : "AW1");
            i += 2; continue;
        }
        if (starts_with(rem, "au") || starts_with(rem, "aw")) { out.emplace_back("AO1"); i += 2; continue; }
        if (starts_with(rem, "ar")) { out.insert(out.end(), {"AA1","R"}); i += 2; continue; }
        if (starts_with(rem, "or")) { out.insert(out.end(), {"AO1","R"}); i += 2; continue; }
        if (starts_with(rem, "ir") || starts_with(rem, "ur") || starts_with(rem, "er")) {
            out.emplace_back("ER1"); i += 2; continue;
        }
        if (starts_with(rem, "ie")) { out.emplace_back("IY1"); i += 2; continue; }
        if (starts_with(rem, "ue") || starts_with(rem, "ui")) { out.emplace_back("UW1"); i += 2; continue; }

        // Deduplicate double consonants (e.g. pepper, butter, sells)
        if (next == ch && !is_vowel_char(ch)) { ++i; continue; }

        if (silent_e && i == len - 3) {
            if (ch == 'a') { out.emplace_back("EY1"); ++i; continue; }
            if (ch == 'e') { out.emplace_back("IY1"); ++i; continue; }
            if (ch == 'i') { out.emplace_back("AY1"); ++i; continue; }
            if (ch == 'o') { out.emplace_back("OW1"); ++i; continue; }
            if (ch == 'u') { out.emplace_back("UW1"); ++i; continue; }
        }

        switch (ch) {
        case 'a': out.emplace_back("AE1"); break;
        case 'e': out.emplace_back("EH1"); break;
        case 'i': out.emplace_back("IH1"); break;
        case 'o': out.emplace_back("AA1"); break;
        case 'u': out.emplace_back("AH1"); break;
        case 'y': out.emplace_back(i == 0 ? "Y" : (i + 1 == len ? "IY0" : "IH1")); break;
        case 'c': out.emplace_back((next == 'e' || next == 'i' || next == 'y') ? "S" : "K"); break;
        case 'g': out.emplace_back((next == 'e' || next == 'i' || next == 'y') ? "JH" : "G"); break;
        case 'j': out.emplace_back("JH"); break;
        case 'q': out.emplace_back("K"); break;
        case 'x': out.insert(out.end(), {"K","S"}); break;
        case 'h': out.emplace_back("HH"); break;
        default:
            if (ch >= 'a' && ch <= 'z') {
                out.emplace_back(1, static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            }
            break;
        }
        ++i;
    }

    bool saw_primary = false;
    for (std::string& s : out) {
        if (!s.empty() && s.back() == '1') {
            if (!saw_primary) saw_primary = true;
            else s.back() = '0';
        }
    }
    return out;
}

void write_u16(std::ostream& out, const std::uint16_t v) {
    const char bytes[2]{static_cast<char>(v & 0xFFU), static_cast<char>((v >> 8U) & 0xFFU)};
    out.write(bytes, 2);
}

void write_u32(std::ostream& out, const std::uint32_t v) {
    const char bytes[4]{
        static_cast<char>(v & 0xFFU),
        static_cast<char>((v >> 8U) & 0xFFU),
        static_cast<char>((v >> 16U) & 0xFFU),
        static_cast<char>((v >> 24U) & 0xFFU)};
    out.write(bytes, 4);
}

void write_i24(std::ostream& out, const std::int32_t v) {
    const char bytes[3]{
        static_cast<char>(v & 0xFF),
        static_cast<char>((v >> 8) & 0xFF),
        static_cast<char>((v >> 16) & 0xFF)};
    out.write(bytes, 3);
}

} // namespace

VoiceConfig SpeechSynthesizer::preset_config(const VoicePreset preset) {
    VoiceConfig c;
    c.voice = preset;
    switch (preset) {
    case VoicePreset::abigail:
        c.fundamental_hz = 205.0F;
        c.vocal_tract_length_m = 0.148F;
        c.open_quotient = 0.62F;
        c.breathiness = 0.11F;
        c.articulation = 0.82F;
        c.roboticity = 0.68F;
        break;
    case VoicePreset::baritone:
        c.fundamental_hz = 94.0F;
        c.vocal_tract_length_m = 0.184F;
        c.lung_pressure_pascals = 920.0F;
        c.open_quotient = 0.52F;
        c.roboticity = 0.62F;
        break;
    case VoicePreset::tenor:
        c.fundamental_hz = 146.0F;
        c.vocal_tract_length_m = 0.162F;
        c.open_quotient = 0.58F;
        c.roboticity = 0.45F;
        c.intonation_depth = 0.90F;
        break;
    case VoicePreset::soprano:
        c.fundamental_hz = 248.0F;
        c.vocal_tract_length_m = 0.138F;
        c.open_quotient = 0.64F;
        c.breathiness = 0.12F;
        c.roboticity = 0.52F;
        c.intonation_depth = 0.90F;
        break;
    case VoicePreset::robot_classic:
        c.fundamental_hz = 112.0F;
        c.vocal_tract_length_m = 0.172F;
        c.roboticity = 1.0F;
        c.intonation_depth = 0.15F;
        c.articulation = 0.88F;
        c.breathiness = 0.04F;
        c.open_quotient = 0.48F;
        break;
    case VoicePreset::abel:
    case VoicePreset::custom:
    default:
        break;
    }
    return c;
}

VoicePreset SpeechSynthesizer::parse_voice(const std::string_view name) {
    if (name == "abel") return VoicePreset::abel;
    if (name == "abigail") return VoicePreset::abigail;
    if (name == "baritone") return VoicePreset::baritone;
    if (name == "tenor") return VoicePreset::tenor;
    if (name == "soprano") return VoicePreset::soprano;
    if (name == "robot_classic" || name == "robot") return VoicePreset::robot_classic;
    if (name == "custom") return VoicePreset::custom;
    throw std::invalid_argument("Unknown voice preset: " + std::string(name));
}

std::string_view SpeechSynthesizer::voice_name(const VoicePreset preset) {
    switch (preset) {
    case VoicePreset::abel: return "abel";
    case VoicePreset::abigail: return "abigail";
    case VoicePreset::baritone: return "baritone";
    case VoicePreset::tenor: return "tenor";
    case VoicePreset::soprano: return "soprano";
    case VoicePreset::robot_classic: return "robot_classic";
    case VoicePreset::custom: return "custom";
    }
    return "abel";
}

std::string_view SpeechSynthesizer::kind_name(const PhonemeKind kind) {
    switch (kind) {
    case PhonemeKind::vowel: return "vowel";
    case PhonemeKind::diphthong: return "diphthong";
    case PhonemeKind::nasal: return "nasal";
    case PhonemeKind::liquid: return "liquid";
    case PhonemeKind::voiced_fric: return "voiced_fric";
    case PhonemeKind::fricative: return "fricative";
    case PhonemeKind::affricate: return "affricate";
    case PhonemeKind::plosive: return "plosive";
    case PhonemeKind::aspiration: return "aspiration";
    case PhonemeKind::silence: return "silence";
    }
    return "silence";
}

std::vector<VoicePreset> SpeechSynthesizer::list_presets() {
    return {
        VoicePreset::abel,
        VoicePreset::abigail,
        VoicePreset::baritone,
        VoicePreset::tenor,
        VoicePreset::soprano,
        VoicePreset::robot_classic
    };
}

SpeechSynthesizer::SpeechSynthesizer(VoiceConfig config)
    : config_(std::move(config)), air_state_{} {
    const AirProperties& air = config_.air;
    if (config_.sample_rate < 8000 || config_.sample_rate > 192000 ||
        !std::isfinite(config_.fundamental_hz) || config_.fundamental_hz < 50.0F || config_.fundamental_hz > 420.0F ||
        !std::isfinite(config_.lung_pressure_pascals) || config_.lung_pressure_pascals <= 0.0F || config_.lung_pressure_pascals > 4000.0F ||
        !std::isfinite(config_.vocal_tract_length_m) || config_.vocal_tract_length_m < 0.09F || config_.vocal_tract_length_m > 0.26F ||
        !std::isfinite(config_.speech_rate) || config_.speech_rate < 0.4F || config_.speech_rate > 2.5F ||
        !std::isfinite(air.temperature_celsius) || air.temperature_celsius < -40.0F || air.temperature_celsius > 60.0F ||
        !std::isfinite(air.pressure_pascals) || air.pressure_pascals < 25000.0F || air.pressure_pascals > 150000.0F ||
        !std::isfinite(air.oxygen_fraction) || air.oxygen_fraction < 0.10F || air.oxygen_fraction > 0.45F ||
        !std::isfinite(air.helium_fraction) || air.helium_fraction < 0.0F || air.helium_fraction > 0.85F ||
        air.oxygen_fraction + air.helium_fraction > 0.99F ||
        !std::isfinite(air.relative_humidity) || air.relative_humidity < 0.0F || air.relative_humidity > 1.0F ||
        !std::isfinite(air.gravity_m_s2) || air.gravity_m_s2 < 0.0F || air.gravity_m_s2 > 30.0F ||
        !std::isfinite(air.airway_vertical_fraction) || air.airway_vertical_fraction < -1.0F || air.airway_vertical_fraction > 1.0F ||
        !std::isfinite(air.ambient_wind_m_s) || air.ambient_wind_m_s < 0.0F || air.ambient_wind_m_s > 45.0F) {
        throw std::invalid_argument("Voice and atmospheric parameters are outside supported physical ranges");
    }

    const float temp_k = air.temperature_celsius + 273.15F;
    const float p_sat = 610.94F * std::exp(17.625F * air.temperature_celsius / (air.temperature_celsius + 243.04F));
    const float vapor_p = std::min(p_sat * air.relative_humidity, air.pressure_pascals * 0.10F);
    const float dry_p = std::max(1000.0F, air.pressure_pascals - vapor_p);

    const float he_frac = std::clamp(air.helium_fraction, 0.0F, 0.85F);
    const float vapor_frac = vapor_p / air.pressure_pascals;
    const float dry_total = 1.0F - vapor_frac;
    const float mole_air = dry_total * (1.0F - he_frac);
    const float mole_he = dry_total * he_frac;

    const float molar_mass = mole_air * kMolarMassDryAir + mole_he * kMolarMassHelium + vapor_frac * kMolarMassWater;
    const float r_mix = (kUniversalR * 1000.0F) / molar_mass;
    const float cv_mix = mole_air * (2.5F * kUniversalR) + mole_he * (1.5F * kUniversalR) + vapor_frac * (3.0F * kUniversalR);
    const float gamma_mix = (cv_mix + kUniversalR) / cv_mix;

    const float density = air.pressure_pascals / (r_mix * temp_k);
    const float sound_speed = std::sqrt(gamma_mix * r_mix * temp_k);
    const float impedance = density * sound_speed;

    // Sutherland viscosity law blended with helium
    const float sutherland_air = 1.716e-5F * std::pow(temp_k / 273.15F, 1.5F) * ((273.15F + 110.4F) / (temp_k + 110.4F));
    const float mu_he = 1.96e-5F * std::pow(temp_k / 293.15F, 0.66F);
    const float viscosity = sutherland_air * (1.0F - he_frac) + mu_he * he_frac;

    const float hydrostatic_drop = density * air.gravity_m_s2 * config_.vocal_tract_length_m * air.airway_vertical_fraction;
    const float wind_pressure = 0.5F * density * air.ambient_wind_m_s * air.ambient_wind_m_s;
    const float subglottal_p = std::max(0.0F, config_.lung_pressure_pascals - hydrostatic_drop - wind_pressure);
    const float airflow_v = subglottal_p > 0.0F ? std::sqrt(2.0F * subglottal_p / std::max(density, 0.05F)) : 0.0F;
    const float reynolds = (density * airflow_v * 0.0028F) / viscosity;

    air_state_ = {
        density,
        sound_speed,
        molar_mass,
        gamma_mix,
        viscosity,
        impedance,
        dry_p * air.oxygen_fraction,
        dry_p * he_frac,
        hydrostatic_drop,
        wind_pressure,
        subglottal_p,
        airflow_v,
        reynolds,
        std::clamp((sound_speed / kRefSoundSpeed) * (0.17F / config_.vocal_tract_length_m), 0.58F, 2.25F),
        std::clamp(std::sqrt(viscosity / kRefViscosity) * std::sqrt(density / 1.20F), 0.70F, 1.50F),
        subglottal_p < 40.0F
    };
}

const VoiceConfig& SpeechSynthesizer::config() const noexcept { return config_; }
AirState SpeechSynthesizer::air_state() const noexcept { return air_state_; }

std::vector<Phoneme> SpeechSynthesizer::phonemize(const std::string_view text) const {
    if (text.size() > 100000U) {
        throw std::length_error("Text input exceeds the 100,000-byte limit");
    }
    const std::string expanded = expand_numbers(text);
    const auto& dict = dictionary();

    std::vector<Phoneme> phonemes;
    struct Clause { std::size_t start; std::size_t end; char punct; };
    std::vector<Clause> clauses;
    std::size_t clause_start = 0;

    for (std::size_t i = 0; i < expanded.size();) {
        const unsigned char raw = static_cast<unsigned char>(expanded[i]);
        const char cur = expanded[i];

        // Direct ARPABET block: /SH IY1 S EH1 L Z/
        if (cur == '/') {
            const std::size_t close = expanded.find('/', i + 1);
            if (close != std::string::npos) {
                std::istringstream iss(expanded.substr(i + 1, close - i - 1));
                std::string token;
                while (iss >> token) {
                    if (token == "-" || token == "_") phonemes.push_back(make_pause("pause", 0.09F));
                    else phonemes.push_back(make_phoneme_from_code(token, "/" + token + "/", "arpabet"));
                }
                i = close + 1;
                continue;
            }
        }

        if (std::isspace(raw) != 0) {
            if (!phonemes.empty() && phonemes.back().kind != PhonemeKind::silence) {
                phonemes.push_back(make_pause(" ", 0.032F));
            }
            ++i;
            continue;
        }
        if (cur == '.' || cur == '!' || cur == '?' || cur == ',' || cur == ';' || cur == ':') {
            clauses.push_back({clause_start, phonemes.size(), cur});
            const bool major = (cur == '.' || cur == '!' || cur == '?');
            phonemes.push_back(make_pause(std::string(1, cur), major ? 0.22F : 0.125F));
            clause_start = phonemes.size();
            ++i;
            continue;
        }
        if (std::isalpha(raw) == 0) { ++i; continue; }

        std::size_t end = i + 1;
        while (end < expanded.size() &&
               (std::isalpha(static_cast<unsigned char>(expanded[end])) != 0 || expanded[end] == '\'')) {
            ++end;
        }
        std::string word_raw = expanded.substr(i, end - i);
        std::string lower = word_raw;
        std::transform(lower.begin(), lower.end(), lower.begin(),
            [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

        const auto it = dict.find(lower);
        if (it != dict.end()) {
            for (const std::string& code : it->second) {
                phonemes.push_back(make_phoneme_from_code(code, word_raw, "dict"));
            }
        } else {
            const auto guessed = spell_to_phonemes(lower);
            for (const std::string& code : guessed) {
                phonemes.push_back(make_phoneme_from_code(code, word_raw, "rules"));
            }
        }
        i = end;
    }
    if (clause_start < phonemes.size()) {
        clauses.push_back({clause_start, phonemes.size(), '.'});
    }

    const float rate_scale = 1.0F / std::clamp(config_.speech_rate, 0.4F, 2.5F);
    const float prosody_weight = config_.intonation_depth * (1.0F - 0.68F * config_.roboticity);

    for (const Clause& cl : clauses) {
        const float count = static_cast<float>(std::max<std::size_t>(1, cl.end - cl.start));
        const bool is_q = (cl.punct == '?');
        const bool is_ex = (cl.punct == '!');
        const bool is_comma = (cl.punct == ',' || cl.punct == ';' || cl.punct == ':');

        for (std::size_t k = cl.start; k < cl.end; ++k) {
            Phoneme& p = phonemes[k];
            if (p.kind == PhonemeKind::silence) continue;
            const float t = static_cast<float>(k - cl.start) / count;
            float pitch = 1.0F;
            if (is_q) pitch = (t > 0.65F) ? 0.98F + ((t - 0.65F) / 0.35F) * 0.28F : 1.06F - t * 0.10F;
            else if (is_ex) pitch = 1.14F - t * 0.18F;
            else if (is_comma) pitch = (t > 0.72F) ? 0.96F + ((t - 0.72F) / 0.28F) * 0.14F : 1.05F - t * 0.10F;
            else pitch = 1.07F - t * 0.17F;

            if (p.stress == 1) {
                pitch *= 1.0F + 0.08F * std::max(0.25F, 1.0F - config_.roboticity * 0.55F);
                p.duration_seconds *= 1.14F;
            } else if (p.stress == 0 && (p.kind == PhonemeKind::vowel || p.kind == PhonemeKind::diphthong)) {
                p.duration_seconds *= 0.86F;
            }
            p.pitch_scale = 1.0F + (pitch - 1.0F) * prosody_weight;

            if (t > 0.85F && (p.kind == PhonemeKind::vowel || p.kind == PhonemeKind::diphthong)) {
                p.duration_seconds *= 1.16F;
            }
            const bool is_cons = (p.kind == PhonemeKind::plosive || p.kind == PhonemeKind::fricative || p.kind == PhonemeKind::affricate);
            const float eff_scale = is_cons ? std::max(0.62F, rate_scale * (0.72F + 0.28F * config_.articulation)) : rate_scale;
            p.duration_seconds = std::clamp(p.duration_seconds * eff_scale, 0.030F, 0.45F);
        }
    }

    for (Phoneme& p : phonemes) {
        if (p.kind == PhonemeKind::silence) {
            const float scale = (p.symbol == " ") ? std::clamp(rate_scale, 0.65F, 1.35F) : std::clamp(rate_scale, 0.70F, 1.50F);
            p.duration_seconds *= scale;
            if (p.symbol == " ") p.duration_seconds *= (1.15F - 0.35F * config_.articulation);
        }
    }
    return phonemes;
}

std::vector<float> SpeechSynthesizer::synthesize(const std::string_view text) const {
    return synthesize_detailed(text).audio;
}

SynthesisOutput SpeechSynthesizer::synthesize_detailed(const std::string_view text) const {
    const std::vector<Phoneme> phonemes = phonemize(text);
    const float sr = static_cast<float>(config_.sample_rate);
    const std::size_t max_samples = kMaxSpeechSeconds * static_cast<std::size_t>(config_.sample_rate);

    std::size_t total_samples = 0;
    std::vector<std::size_t> durations;
    durations.reserve(phonemes.size());
    for (const Phoneme& p : phonemes) {
        const std::size_t n = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(p.duration_seconds * sr)));
        if (n > max_samples - total_samples) {
            throw std::length_error("Generated speech exceeds the five-minute limit");
        }
        durations.push_back(n);
        total_samples += n;
    }

    SynthesisOutput out;
    out.air_state = air_state_;
    if (total_samples == 0) return out;

    out.audio.resize(total_samples, 0.0F);
    out.phonemes.reserve(phonemes.size());

    std::mt19937 rng(config_.noise_seed);
    std::normal_distribution<float> gauss(0.0F, 1.0F);
    std::uniform_real_distribution<float> uni(-0.5F, 0.5F);

    const float tract_scale = air_state_.tract_scale_factor;
    const float bw_scale = air_state_.bandwidth_scale_factor;
    const float oxygen_factor = std::clamp(std::sqrt(config_.air.oxygen_fraction / 0.2095F), 0.72F, 1.32F);
    const float flow_scale = std::clamp(air_state_.airflow_velocity_m_s / 37.5F, 0.0F, 1.45F);
    const float density_scale = std::clamp(std::sqrt(air_state_.density_kg_m3 / 1.19F), 0.55F, 1.45F);
    const float re_turb = std::clamp(std::sqrt(air_state_.reynolds_number / 6500.0F), 0.45F, 1.50F);
    const float imp_gain = std::clamp(std::sqrt(air_state_.acoustic_impedance / 410.0F), 0.65F, 1.35F);

    AllPoleResonator f1, f2, f3, f4, nasal;
    BandpassResonator fric1, fric2, aspire;
    float cur_f1 = 500.0F * tract_scale, cur_f2 = 1500.0F * tract_scale, cur_f3 = 2500.0F * tract_scale;
    float cur_bw1 = 75.0F * bw_scale, cur_bw2 = 100.0F * bw_scale, cur_bw3 = 140.0F * bw_scale;
    f1.tune(cur_f1, cur_bw1, sr);
    f2.tune(cur_f2, cur_bw2, sr);
    f3.tune(cur_f3, cur_bw3, sr);
    f4.tune(3550.0F * tract_scale, 190.0F * bw_scale, sr);
    nasal.tune(265.0F * tract_scale, 55.0F * bw_scale, sr);

    float phase = 0.0F, prev_flow = 0.0F, prev_lip = 0.0F, prev_noise = 0.0F;
    float elapsed = 0.0F, prev_f0 = config_.fundamental_hz;
    std::size_t cursor = 0;

    const float vib_depth = 0.011F * (1.0F - 0.85F * config_.roboticity);
    const float jit_depth = 0.004F * (1.0F - 0.90F * config_.roboticity);
    const float glide_base = 1.0F - std::exp(-1.0F / (sr * (0.012F + (1.0F - config_.articulation) * 0.020F)));

    for (std::size_t pi = 0; pi < phonemes.size(); ++pi) {
        const Phoneme& p = phonemes[pi];
        const std::size_t n_samples = durations[pi];
        const Phoneme* prev_p = (pi > 0) ? &phonemes[pi - 1] : nullptr;
        const Phoneme* next_p = (pi + 1 < phonemes.size()) ? &phonemes[pi + 1] : nullptr;

        out.phonemes.push_back({
            p.symbol, p.word, p.kind, p.stress,
            static_cast<float>(cursor) / sr,
            static_cast<float>(cursor + n_samples) / sr,
            {p.formants_hz[0] * tract_scale, p.formants_hz[1] * tract_scale, p.formants_hz[2] * tract_scale},
            p.source
        });

        if (p.kind == PhonemeKind::silence) {
            for (std::size_t i = 0; i < n_samples; ++i) {
                const float tail = f4.process(f3.process(f2.process(f1.process(0.0F))));
                const float rad = tail - 0.94F * prev_lip;
                prev_lip = tail;
                out.audio[cursor++] = rad * 0.35F;
            }
            elapsed += p.duration_seconds;
            continue;
        }

        float tf1 = p.formants_hz[0], tf2 = p.formants_hz[1], tf3 = p.formants_hz[2];
        float ef1 = p.end_formants_hz[0], ef2 = p.end_formants_hz[1], ef3 = p.end_formants_hz[2];

        if (p.kind == PhonemeKind::aspiration && next_p &&
            (next_p->kind == PhonemeKind::vowel || next_p->kind == PhonemeKind::diphthong)) {
            tf1 = ef1 = next_p->formants_hz[0];
            tf2 = ef2 = next_p->formants_hz[1];
            tf3 = ef3 = next_p->formants_hz[2];
        }

        float ff1 = p.frication_hz[0] * std::min(tract_scale, 1.38F);
        float ff2 = p.frication_hz[1] * std::min(tract_scale, 1.38F);
        if ((p.symbol == "K" || p.symbol == "G") && next_p &&
            (next_p->kind == PhonemeKind::vowel || next_p->kind == PhonemeKind::diphthong)) {
            const float shift = std::clamp(next_p->formants_hz[1] / 1450.0F, 0.72F, 1.35F);
            ff1 *= shift;
            ff2 *= shift;
            tf2 = next_p->formants_hz[1] * 0.85F + 280.0F;
        }
        if (p.frication_gain > 0.0F) {
            fric1.tune(ff1, p.frication_bw_hz[0], sr);
            fric2.tune(ff2, p.frication_bw_hz[1], sr);
        }
        aspire.tune(tf2 * tract_scale, 420.0F * bw_scale, sr);

        const bool is_vowel_like = (p.kind == PhonemeKind::vowel || p.kind == PhonemeKind::diphthong);
        const bool is_nasal = (p.kind == PhonemeKind::nasal);
        const bool is_plosive = (p.kind == PhonemeKind::plosive);
        const bool is_affricate = (p.kind == PhonemeKind::affricate);
        const bool is_fric = (p.kind == PhonemeKind::fricative || p.kind == PhonemeKind::voiced_fric);
        const float prev_locus = (prev_p != nullptr) ? prev_p->locus_f2_hz : -1.0F;
        constexpr std::size_t kCtrlStep = 16;

        for (std::size_t i = 0; i < n_samples; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1, n_samples - 1));
            const float local_t = static_cast<float>(i) / sr;
            const float rem_t = p.duration_seconds - local_t;

            if (i % kCtrlStep == 0) {
                const float g = (p.kind == PhonemeKind::diphthong) ? std::clamp((u - 0.18F) / 0.68F, 0.0F, 1.0F) : 0.0F;
                const float sg = 0.5F - 0.5F * std::cos(kPi * g);
                const float df1 = (tf1 + (ef1 - tf1) * sg) * tract_scale;
                float df2 = (tf2 + (ef2 - tf2) * sg) * tract_scale;
                const float df3 = (tf3 + (ef3 - tf3) * sg) * tract_scale;

                if (is_vowel_like && prev_locus > 0.0F && u < 0.25F) {
                    const float ob = 1.0F - u / 0.25F;
                    df2 = df2 * (1.0F - ob * 0.55F) + prev_locus * tract_scale * (ob * 0.55F);
                }

                const float alpha = 1.0F - std::pow(1.0F - glide_base, static_cast<float>(kCtrlStep));
                cur_f1 += (df1 - cur_f1) * alpha;
                cur_f2 += (df2 - cur_f2) * alpha;
                cur_f3 += (df3 - cur_f3) * alpha;
                cur_bw1 += (p.bandwidths_hz[0] * bw_scale - cur_bw1) * alpha;
                cur_bw2 += (p.bandwidths_hz[1] * bw_scale - cur_bw2) * alpha;
                cur_bw3 += (p.bandwidths_hz[2] * bw_scale - cur_bw3) * alpha;
                f1.tune(cur_f1, cur_bw1, sr);
                f2.tune(cur_f2, cur_bw2, sr);
                f3.tune(cur_f3, cur_bw3, sr);
            }

            const float target_f0 = config_.fundamental_hz * p.pitch_scale;
            prev_f0 += (target_f0 - prev_f0) * (0.0022F + 0.004F * config_.roboticity);
            const float vib = 1.0F + vib_depth * std::sin(2.0F * kPi * 5.3F * (elapsed + local_t));
            const float jit = 1.0F + jit_depth * uni(rng);
            const float freq = std::clamp(prev_f0 * vib * jit, 45.0F, 500.0F);
            phase += freq / sr;
            if (phase >= 1.0F) phase -= std::floor(phase);

            const float flow = glottal_flow(phase, config_.open_quotient);
            const float dflow = (flow - prev_flow) * (sr / freq) * 0.085F;
            prev_flow = flow;

            const float harmonic_core = dflow + config_.roboticity * 0.065F * std::sin(4.0F * kPi * phase);
            const float white = gauss(rng);
            const float bright_noise = white - 0.45F * prev_noise;
            prev_noise = white;

            float voice_env = 0.0F;
            if (p.voiced) {
                const float atk = is_plosive ? 0.004F : 0.005F;
                const float rel = is_plosive ? 0.005F : 0.007F;
                voice_env = std::clamp(std::min(local_t / atk, rem_t / rel), 0.0F, 1.0F);
            }

            float fric_env = 0.0F, burst_env = 0.0F, aspire_env = 0.0F;
            if (is_plosive) {
                const float closure_end = p.duration_seconds * (p.voiced ? 0.44F : 0.48F);
                const float burst_end = closure_end + 0.011F;
                if (local_t < closure_end) {
                    voice_env *= p.voiced ? 0.22F : 0.0F;
                } else if (local_t < burst_end) {
                    burst_env = std::sin(kPi * (local_t - closure_end) / 0.011F) * (p.voiced ? 0.90F : 1.35F);
                    voice_env *= p.voiced ? 0.45F : 0.05F;
                } else {
                    const float vot_u = (local_t - burst_end) / std::max(0.005F, p.duration_seconds - burst_end);
                    aspire_env = (1.0F - vot_u) * (p.voiced ? 0.14F : 0.52F);
                    voice_env *= p.voiced ? (0.6F + 0.4F * vot_u) : 0.0F;
                }
            } else if (is_affricate) {
                const float closure_end = p.duration_seconds * 0.28F;
                if (local_t < closure_end) {
                    voice_env *= p.voiced ? 0.18F : 0.0F;
                } else {
                    const float fu = (local_t - closure_end) / std::max(0.008F, p.duration_seconds - closure_end);
                    fric_env = std::clamp(std::min(fu / 0.08F, (1.0F - fu) / 0.22F), 0.0F, 1.0F) * 1.1F;
                    voice_env *= p.voiced ? 0.42F : 0.0F;
                }
            } else if (is_fric) {
                fric_env = std::clamp(std::min(local_t / 0.009F, rem_t / 0.010F), 0.0F, 1.0F);
                if (p.voiced) voice_env *= 0.62F;
            } else if (p.kind == PhonemeKind::aspiration) {
                aspire_env = std::clamp(std::min(local_t / 0.007F, rem_t / 0.010F), 0.0F, 1.0F) * 0.68F;
            } else if (is_vowel_like) {
                aspire_env = config_.breathiness * 0.16F * voice_env;
            }

            const float voiced_excite = harmonic_core * voice_env * oxygen_factor * flow_scale * density_scale * imp_gain +
                white * aspire_env * 0.22F * flow_scale * re_turb;
            const float c_out = f4.process(f3.process(f2.process(f1.process(voiced_excite))));
            float vocal_sig = c_out;
            if (is_nasal) {
                const float n_sig = nasal.process(voiced_excite * 0.9F);
                const float oral_mix = std::clamp(1.0F - 0.52F * config_.nasality, 0.2F, 1.0F);
                vocal_sig = c_out * oral_mix + n_sig * 0.85F * config_.nasality;
            }

            float noise_branch = 0.0F;
            const float noise_drive = bright_noise * flow_scale * density_scale * re_turb;
            if (fric_env > 0.0F || burst_env > 0.0F) {
                noise_branch = (0.58F * fric1.process(noise_drive) + 0.42F * fric2.process(noise_drive)) *
                    p.frication_gain * (fric_env * 0.92F + burst_env * 1.45F);
            }
            if (aspire_env > 0.0F && (p.kind == PhonemeKind::aspiration || is_plosive)) {
                noise_branch += aspire.process(white * flow_scale) * aspire_env * 0.55F;
            }

            const float raw = vocal_sig * 1.15F + noise_branch * 1.55F;
            const float radiated = raw - 0.88F * prev_lip;
            prev_lip = raw;
            const float sample = radiated * 0.72F + raw * 0.28F;
            if (!std::isfinite(sample)) {
                throw std::runtime_error("Speech synthesis produced a non-finite audio sample");
            }
            out.audio[cursor++] = sample;
        }
        elapsed += p.duration_seconds;
    }

    // Optional subtle early room reflections
    const float rev = std::clamp(config_.air.room_reverb, 0.0F, 0.45F);
    if (rev > 0.005F) {
        const std::size_t d1 = static_cast<std::size_t>(sr * 0.019F);
        const std::size_t d2 = static_cast<std::size_t>(sr * 0.037F);
        std::vector<float> wet(total_samples, 0.0F);
        for (std::size_t i = 0; i < total_samples; ++i) {
            if (i >= d1) wet[i] += out.audio[i - d1] * 0.55F;
            if (i >= d2) wet[i] += out.audio[i - d2] * 0.32F;
        }
        for (std::size_t i = 0; i < total_samples; ++i) {
            out.audio[i] = out.audio[i] * (1.0F - rev * 0.4F) + wet[i] * rev * 0.75F;
        }
    }

    // Consistent loudness normalization + gentle soft limiter
    float raw_peak = 0.0F;
    for (const float s : out.audio) raw_peak = std::max(raw_peak, std::abs(s));
    double sum_sq = 0.0;
    if (raw_peak > 1e-6F) {
        const float target = air_state_.flow_warning ? 0.18F : 0.84F;
        const float gain = std::min(target / raw_peak, 18.0F);
        for (float& s : out.audio) {
            s = std::tanh(s * gain * 1.12F) * 0.92F;
            out.peak_amplitude = std::max(out.peak_amplitude, std::abs(s));
            sum_sq += static_cast<double>(s) * static_cast<double>(s);
        }
    }
    out.rms_amplitude = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(total_samples)));
    out.duration_seconds = static_cast<float>(total_samples) / sr;
    return out;
}

void SpeechSynthesizer::write_wav(
    const std::string& path,
    const std::vector<float>& audio,
    const std::uint16_t bits_per_sample) const {
    if (bits_per_sample != 16 && bits_per_sample != 24) {
        throw std::invalid_argument("WAV bit depth must be 16 or 24");
    }
    const std::uint32_t bytes_per_sample = bits_per_sample / 8U;
    const std::uint64_t data_bytes_64 = static_cast<std::uint64_t>(audio.size()) * bytes_per_sample;
    if (data_bytes_64 > std::numeric_limits<std::uint32_t>::max() - 36U) {
        throw std::length_error("Audio is too large for a standard WAV file");
    }
    const auto data_bytes = static_cast<std::uint32_t>(data_bytes_64);

    std::ofstream output(path, std::ios::binary);
    if (!output) throw std::runtime_error("Could not open output WAV file: " + path);
    output.write("RIFF", 4);
    write_u32(output, 36U + data_bytes);
    output.write("WAVE", 4);
    output.write("fmt ", 4);
    write_u32(output, 16U);
    write_u16(output, 1U);
    write_u16(output, 1U);
    write_u32(output, config_.sample_rate);
    write_u32(output, config_.sample_rate * bytes_per_sample);
    write_u16(output, static_cast<std::uint16_t>(bytes_per_sample));
    write_u16(output, bits_per_sample);
    output.write("data", 4);
    write_u32(output, data_bytes);

    for (const float sample : audio) {
        if (!std::isfinite(sample)) throw std::invalid_argument("WAV samples must be finite");
        const float clipped = std::clamp(sample, -1.0F, 1.0F);
        if (bits_per_sample == 16) {
            const auto pcm = static_cast<std::int16_t>(std::lrint(clipped * (clipped < 0.0F ? 32768.0F : 32767.0F)));
            write_u16(output, static_cast<std::uint16_t>(pcm));
        } else {
            const auto pcm = static_cast<std::int32_t>(std::lrint(clipped * 8388607.0F));
            write_i24(output, pcm);
        }
    }
    if (!output) throw std::runtime_error("Failed while writing WAV file: " + path);
}

} // namespace abel
