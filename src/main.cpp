#include "abel/tts.hpp"

#include <exception>
#include <iostream>
#include <string>

namespace {

void print_help() {
    std::cout << "ABEL physical speech synthesizer\n"
              << "Usage: abel --say \"text to speak\" [--voice abel|abigail] [--output speech.wav]\n"
              << "         abel --help\n";
}

int run_speech(const int argc, char* argv[]) {
    if (argc < 3) {
        print_help();
        return 2;
    }

    const std::string text = argv[2];
    std::string output_path = "speech.wav";
    abel::VoicePreset voice = abel::VoicePreset::abel;
    for (int index = 3; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--output" && index + 1 < argc) {
            output_path = argv[++index];
        } else if (argument == "--voice" && index + 1 < argc) {
            const std::string voice_name = argv[++index];
            if (voice_name == "abel") {
                voice = abel::VoicePreset::abel;
            } else if (voice_name == "abigail") {
                voice = abel::VoicePreset::abigail;
            } else {
                std::cerr << "Unknown voice: " << voice_name << '\n';
                return 2;
            }
        } else {
            std::cerr << "Unexpected or incomplete argument: " << argument << '\n';
            print_help();
            return 2;
        }
    }

    abel::VoiceConfig config;
    config.voice = voice;
    const abel::SpeechSynthesizer synthesizer(config);
    const std::vector<float> audio = synthesizer.synthesize(text);
    if (audio.empty()) {
        std::cerr << "No speakable text was provided.\n";
        return 2;
    }
    synthesizer.write_wav(output_path, audio);

    const abel::AirState air = synthesizer.air_state();
    const float duration_seconds =
        static_cast<float>(audio.size()) / static_cast<float>(synthesizer.config().sample_rate);
    std::cout << "Wrote " << output_path << " (" << duration_seconds << " s, "
              << synthesizer.config().sample_rate << " Hz mono PCM)\n"
              << "Air density: " << air.density_kg_m3 << " kg/m^3; sound speed: "
              << air.sound_speed_m_s << " m/s; O2 partial pressure: "
              << air.oxygen_partial_pressure_pa << " Pa; airflow: "
              << air.airflow_velocity_m_s << " m/s\n";
    return 0;
}

} // namespace

int main(const int argc, char* argv[]) {
    try {
        if (argc == 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
            print_help();
            return 0;
        }
        if (argc >= 2 && std::string(argv[1]) == "--say") {
            return run_speech(argc, argv);
        }
        print_help();
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "ABEL: " << error.what() << '\n';
        return 1;
    }
}
