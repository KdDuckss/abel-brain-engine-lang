#!/usr/bin/env python3

import argparse
import json
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate the ABEL Speech Lab WAV gallery.")
    parser.add_argument(
        "--abel",
        type=Path,
        default=ROOT / "build" / "abel",
        help="path to the native ABEL executable",
    )
    args = parser.parse_args()
    executable = args.abel.resolve()
    if not executable.is_file():
        parser.error(f"ABEL executable not found: {executable}")

    examples = json.loads((ROOT / "speech_examples.json").read_text(encoding="utf-8"))
    audio_dir = ROOT / "audio"
    audio_dir.mkdir(exist_ok=True)

    for example in examples:
        output = audio_dir / f"{example['id']}.wav"
        command = [str(executable), "--say", example["text"], "--output", str(output)]
        if "voice" in example:
            command.extend(["--voice", example["voice"]])
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)

    print(f"Generated {len(examples)} speech samples in {audio_dir}")


if __name__ == "__main__":
    main()
