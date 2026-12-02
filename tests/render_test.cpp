// Loudshot offline render tool — ITEM 2 of Phase 6 Release Validation.
// Reads a 48 kHz stereo WAV, processes through the real LoudshotAudioProcessor
// in 128-sample blocks with Smart Master ON, writes the output WAV.
// Usage: RenderTest <input.wav> <output.wav> <presetIndex> [skipSeconds]
#include "LoudshotProcessor.h"
#include "LoudshotEditor.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace
{
constexpr double kFs           = 48000.0;
constexpr int    kBlockSize    = 128;
constexpr int    kChannels     = 2;

void setParamNorm (LoudshotAudioProcessor& proc, const char* id, float norm)
{
    if (auto* par = proc.apvts.getParameter (id))
        par->setValueNotifyingHost (norm);
}

juce::File makeFile (const char* path)
{
    return juce::File (juce::String (path));
}

std::unique_ptr<juce::AudioBuffer<float>> readWav (const juce::File& file,
                                                    int& numFrames,
                                                    double& sampleRate)
{
    juce::WavAudioFormat format;
    auto stream = file.createInputStream();
    if (stream == nullptr)
        return nullptr;
    auto* reader = format.createReaderFor (stream.release(), true);
    if (reader == nullptr)
        return nullptr;

    sampleRate = reader->sampleRate;
    numFrames  = static_cast<int> (reader->lengthInSamples);
    const int  ch = static_cast<int> (reader->numChannels);

    auto buf = std::make_unique<juce::AudioBuffer<float>> (ch, numFrames);
    reader->read (buf.get(), 0, numFrames, 0, true, true);
    delete reader;
    return buf;
}

bool writeWav (const juce::File& file, juce::AudioBuffer<float>& buf, double sampleRate)
{
    juce::WavAudioFormat format;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;

    auto* writer = format.createWriterFor (stream.release(),
                                           sampleRate,
                                           static_cast<unsigned int> (buf.getNumChannels()),
                                           24,
                                           {},
                                           0);
    if (writer == nullptr)
        return false;

    writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
    delete writer;
    return true;
}

void render (const char* inPath, const char* outPath, int preset, int skipSec)
{
    const juce::File inFile  = makeFile (inPath);
    const juce::File outFile = makeFile (outPath);

    int    numFrames = 0;
    double sr        = 0.0;
    auto input = readWav (inFile, numFrames, sr);
    if (input == nullptr)
    {
        std::fprintf (stderr, "ERROR: cannot read %s\n", inPath);
        return;
    }

    const int inputCh = input->getNumChannels();
    std::fprintf (stdout, "  input : %d frames, %.0f Hz, %d ch\n", numFrames, sr, inputCh);

    const int outFrames = numFrames + kBlockSize;
    juce::AudioBuffer<float> output (kChannels, outFrames);
    output.clear();

    LoudshotAudioProcessor proc;
    proc.prepareToPlay (sr, kBlockSize);
    proc.setBypassed (false);

    setParamNorm (proc, ParamIDs::smartMaster, 1.0f);
    setParamNorm (proc, ParamIDs::aiIntensity, 0.75f);
    setParamNorm (proc, ParamIDs::platformPreset,
                  static_cast<float> (preset) / 3.0f);

    (void) proc.apvts.copyState();

    {
        juce::AudioBuffer<float> warm (kChannels, kBlockSize);
        juce::MidiBuffer midi;
        for (int i = 0; i < 2000; ++i)
        {
            warm.clear();
            proc.processBlock (warm, midi);
        }
    }

    juce::AudioBuffer<float> block (kChannels, kBlockSize);
    juce::MidiBuffer midi;
    int inPos  = 0;
    int outPos = 0;

    const int skipFrames = skipSec * static_cast<int> (kFs);
    double grSum    = 0.0;   // compressor GR (dB), measured window only
    double grLimSum = 0.0;   // limiter GR (dB), measured window only
    long   grCount  = 0;

    const int totalBlocks = (numFrames + kBlockSize - 1) / kBlockSize;
    for (int b = 0; b < totalBlocks; ++b)
    {
        block.clear();
        const int avail = juce::jmin (kBlockSize, numFrames - inPos);
        if (avail > 0)
        {
            for (int c = 0; c < kChannels; ++c)
                block.copyFrom (c, 0, *input, c, inPos, avail);
            inPos += avail;
        }
        proc.processBlock (block, midi);

        if (inPos >= skipFrames)
        {
            const auto& rep = proc.getLastReport();
            grSum    += rep.grCompDb;
            grLimSum += rep.grLimDb;
            ++grCount;
        }

        const int written = juce::jmin (kBlockSize, outFrames - outPos);
        for (int c = 0; c < kChannels; ++c)
            output.copyFrom (c, outPos, block, c, 0, written);
        outPos += written;
    }

    const int finalSamples = juce::jmin (outPos, outFrames);
    std::fprintf (stdout, "  output: %d frames written\n", finalSamples);
    if (grCount > 0)
        std::fprintf (stdout, "  GR mean (measured window): comp %.3f dB  lim %.3f dB\n",
                      grSum / grCount, grLimSum / grCount);

    juce::AudioBuffer<float> trimmed (kChannels, finalSamples);
    for (int c = 0; c < kChannels; ++c)
        trimmed.copyFrom (c, 0, output, c, 0, finalSamples);

    if (! writeWav (outFile, trimmed, sr))
        std::fprintf (stderr, "ERROR: cannot write %s\n", outPath);
    else
        std::fprintf (stdout, "  wrote : %s\n", outPath);
}
}   // namespace

int main (int argc, char* argv[])
{
    setvbuf (stdout, nullptr, _IONBF, 0);
    setvbuf (stderr, nullptr, _IONBF, 0);

    juce::MessageManager::getInstance();

    if (argc < 4)
    {
        std::fprintf (stderr, "Usage: RenderTest <in.wav> <out.wav> <presetIdx> [skipSec]\n");
        return 1;
    }

    const int preset   = std::atoi (argv[3]);
    const int skipSec  = argc > 4 ? std::atoi (argv[4]) : 0;
    (void) skipSec;

    std::fprintf (stdout, "LOUDSHOT offline render — preset %d\n", preset);
    render (argv[1], argv[2], preset, skipSec);
    return 0;
}
