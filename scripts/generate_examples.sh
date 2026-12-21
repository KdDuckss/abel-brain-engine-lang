#!/usr/bin/env bash
set -euo pipefail

abel="${1:-./build/abel}"
mkdir -p audio

"$abel" --say "Hello, world!" --output audio/01-greeting.wav
"$abel" --say "Hello! I am ABEL." --output audio/02-introduction.wav
"$abel" --say "My name is ABEL." --output audio/03-name.wav
"$abel" --say "Can you hear this?" --output audio/04-question.wav
"$abel" --say "Thank you!" --output audio/05-thanks.wav
"$abel" --say "I like to make sound." --output audio/06-making-sound.wav
"$abel" --say "Please say hello." --output audio/07-please-say.wav
"$abel" --say "One, two, three." --output audio/08-counting.wav
"$abel" --say "A, E, I, O, U." --output audio/09-vowels.wav
"$abel" --say "Big dogs dig." --output audio/10-plosives.wav
"$abel" --say "She saw five fish." --output audio/11-fricatives.wav
"$abel" --say "Air moves through the voice." --output audio/12-air-and-voice.wav
"$abel" --say "This is a test." --output audio/13-short-phrase.wav
"$abel" --say "She sells seashells by the seashore." --output audio/14-tongue-twister.wav
"$abel" --say "This is ABEL speaking. It can turn text into sounds." --output audio/15-long-attempt.wav
"$abel" --say "The quick brown fox jumps over the lazy dog." --output audio/16-pangram.wav
