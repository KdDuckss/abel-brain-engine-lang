#include "abel/tts.hpp"

// <emscripten/bind.h> is only provided by the Emscripten SDK (em++).
// Guarding with __EMSCRIPTEN__ prevents missing-header errors in native IDEs/compilers.
#ifdef __EMSCRIPTEN__

#include <emscripten/bind.h>

#include <string>
#include <vector>

namespace {

struct SynthOptions {
    std::string voice = "abel";
    float fundamental_hz = 122.0F;
    float vocal_tract_length_m = 0.168F;
    float lung_pressure_pa = 850.0F;
    float speech_rate = 1.0F;
    float articulation = 0.78F;
    float roboticity = 0.72F;
    float breathiness = 0.08F;
    float nasality = 1.0F;
    float intonation_depth = 0.65F;
    float open_quotient = 0.56F;
    float temperature_c = 22.0F;
    float pressure_pa = 101325.0F;
    float oxygen_fraction = 0.2095F;
    float helium_fraction = 0.0F;
    float relative_humidity = 0.45F;
    float gravity_m_s2 = 9.80665F;
    float ambient_wind_m_s = 0.0F;
    float room_reverb = 0.06F;
};

struct PhonemeEvent {
    std::string symbol;
    std::string word;
    std::string kind;
    int stress = 0;
    float start_seconds = 0.0F;
    float end_seconds = 0.0F;
    float f1 = 0.0F;
    float f2 = 0.0F;
    float f3 = 0.0F;
};

struct DetailedResponse {
    std::vector<float> audio;
    std::vector<PhonemeEvent> phonemes;
    abel::AirState air;
    float duration_seconds = 0.0F;
    float peak_amplitude = 0.0F;
    float rms_amplitude = 0.0F;
};

abel::VoiceConfig to_config(const SynthOptions& opt) {
    abel::VoiceConfig cfg;
    cfg.voice = abel::SpeechSynthesizer::parse_voice(opt.voice);
    cfg.fundamental_hz = opt.fundamental_hz;
    cfg.vocal_tract_length_m = opt.vocal_tract_length_m;
    cfg.lung_pressure_pascals = opt.lung_pressure_pa;
    cfg.speech_rate = opt.speech_rate;
    cfg.articulation = opt.articulation;
    cfg.roboticity = opt.roboticity;
    cfg.breathiness = opt.breathiness;
    cfg.nasality = opt.nasality;
    cfg.intonation_depth = opt.intonation_depth;
    cfg.open_quotient = opt.open_quotient;
    cfg.air.temperature_celsius = opt.temperature_c;
    cfg.air.pressure_pascals = opt.pressure_pa;
    cfg.air.oxygen_fraction = opt.oxygen_fraction;
    cfg.air.helium_fraction = opt.helium_fraction;
    cfg.air.relative_humidity = opt.relative_humidity;
    cfg.air.gravity_m_s2 = opt.gravity_m_s2;
    cfg.air.ambient_wind_m_s = opt.ambient_wind_m_s;
    cfg.air.room_reverb = opt.room_reverb;
    return cfg;
}

SynthOptions preset_options(const std::string& voice_name) {
    const abel::VoiceConfig c = abel::SpeechSynthesizer::preset_config(
        abel::SpeechSynthesizer::parse_voice(voice_name));
    SynthOptions opt;
    opt.voice = voice_name;
    opt.fundamental_hz = c.fundamental_hz;
    opt.vocal_tract_length_m = c.vocal_tract_length_m;
    opt.lung_pressure_pa = c.lung_pressure_pascals;
    opt.speech_rate = c.speech_rate;
    opt.articulation = c.articulation;
    opt.roboticity = c.roboticity;
    opt.breathiness = c.breathiness;
    opt.nasality = c.nasality;
    opt.intonation_depth = c.intonation_depth;
    opt.open_quotient = c.open_quotient;
    return opt;
}

std::vector<float> synthesize_text(const std::string& text, const std::string& voice_name) {
    const abel::SpeechSynthesizer synth(abel::SpeechSynthesizer::preset_config(
        abel::SpeechSynthesizer::parse_voice(voice_name)));
    return synth.synthesize(text);
}

DetailedResponse synthesize_detailed(const std::string& text, const SynthOptions& options) {
    const abel::SpeechSynthesizer synth(to_config(options));
    const abel::SynthesisOutput res = synth.synthesize_detailed(text);
    DetailedResponse out;
    out.audio = res.audio;
    out.air = res.air_state;
    out.duration_seconds = res.duration_seconds;
    out.peak_amplitude = res.peak_amplitude;
    out.rms_amplitude = res.rms_amplitude;
    out.phonemes.reserve(res.phonemes.size());
    for (const auto& p : res.phonemes) {
        out.phonemes.push_back({
            p.symbol, p.word, std::string(abel::SpeechSynthesizer::kind_name(p.kind)),
            p.stress, p.start_seconds, p.end_seconds,
            p.formants_hz[0], p.formants_hz[1], p.formants_hz[2]
        });
    }
    return out;
}

} // namespace

EMSCRIPTEN_BINDINGS(abel_speech) {
    emscripten::register_vector<float>("FloatVector");
    emscripten::register_vector<PhonemeEvent>("PhonemeVector");

    emscripten::value_object<SynthOptions>("SynthOptions")
        .field("voice", &SynthOptions::voice)
        .field("fundamentalHz", &SynthOptions::fundamental_hz)
        .field("vocalTractLengthM", &SynthOptions::vocal_tract_length_m)
        .field("lungPressurePa", &SynthOptions::lung_pressure_pa)
        .field("speechRate", &SynthOptions::speech_rate)
        .field("articulation", &SynthOptions::articulation)
        .field("roboticity", &SynthOptions::roboticity)
        .field("breathiness", &SynthOptions::breathiness)
        .field("nasality", &SynthOptions::nasality)
        .field("intonationDepth", &SynthOptions::intonation_depth)
        .field("openQuotient", &SynthOptions::open_quotient)
        .field("temperatureC", &SynthOptions::temperature_c)
        .field("pressurePa", &SynthOptions::pressure_pa)
        .field("oxygenFraction", &SynthOptions::oxygen_fraction)
        .field("heliumFraction", &SynthOptions::helium_fraction)
        .field("relativeHumidity", &SynthOptions::relative_humidity)
        .field("gravityMs2", &SynthOptions::gravity_m_s2)
        .field("ambientWindMs", &SynthOptions::ambient_wind_m_s)
        .field("roomReverb", &SynthOptions::room_reverb);

    emscripten::value_object<abel::AirState>("AirState")
        .field("densityKgM3", &abel::AirState::density_kg_m3)
        .field("soundSpeedMs", &abel::AirState::sound_speed_m_s)
        .field("molarMassGmol", &abel::AirState::molar_mass_g_mol)
        .field("gammaMix", &abel::AirState::gamma_mix)
        .field("dynamicViscosityPaS", &abel::AirState::dynamic_viscosity_pa_s)
        .field("acousticImpedance", &abel::AirState::acoustic_impedance)
        .field("oxygenPartialPressurePa", &abel::AirState::oxygen_partial_pressure_pa)
        .field("heliumPartialPressurePa", &abel::AirState::helium_partial_pressure_pa)
        .field("subglottalPressurePa", &abel::AirState::subglottal_pressure_pa)
        .field("airflowVelocityMs", &abel::AirState::airflow_velocity_m_s)
        .field("reynoldsNumber", &abel::AirState::reynolds_number)
        .field("tractScaleFactor", &abel::AirState::tract_scale_factor)
        .field("flowWarning", &abel::AirState::flow_warning);

    emscripten::value_object<PhonemeEvent>("PhonemeEvent")
        .field("symbol", &PhonemeEvent::symbol)
        .field("word", &PhonemeEvent::word)
        .field("kind", &PhonemeEvent::kind)
        .field("stress", &PhonemeEvent::stress)
        .field("startSeconds", &PhonemeEvent::start_seconds)
        .field("endSeconds", &PhonemeEvent::end_seconds)
        .field("f1", &PhonemeEvent::f1)
        .field("f2", &PhonemeEvent::f2)
        .field("f3", &PhonemeEvent::f3);

    emscripten::value_object<DetailedResponse>("DetailedResponse")
        .field("audio", &DetailedResponse::audio)
        .field("phonemes", &DetailedResponse::phonemes)
        .field("air", &DetailedResponse::air)
        .field("durationSeconds", &DetailedResponse::duration_seconds)
        .field("peakAmplitude", &DetailedResponse::peak_amplitude)
        .field("rmsAmplitude", &DetailedResponse::rms_amplitude);

    emscripten::function("presetOptions", &preset_options);
    emscripten::function("synthesizeText", &synthesize_text);
    emscripten::function("synthesizeDetailed", &synthesize_detailed);
}

#endif // __EMSCRIPTEN__
