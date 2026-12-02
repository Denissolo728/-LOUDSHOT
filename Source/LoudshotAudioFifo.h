// Spec refs: §0.6 (RT contract, lock-free), §2 (threads), §8.1 (FIFO schema: SPSC AbstractFifo,
//            capacity 256, one push per processBlock), §13 Phase 1 (Gate G1 RT contract in place)
#pragma once

#include <JuceHeader.h>

#include <array>
#include <cstdint>

/** One GUI-visible metering snapshot captured from the audio thread.
    POD-only: the struct is copied through a lock-free SPSC FIFO (§8.1). */
struct MeterFrame
{
    float integrated, shortTerm, momentary, lra;
    float truePeakL, truePeakR;
    float grCompDb, grLimDb, correlation;
    std::uint32_t flags;    // bit0 speech | bit1 subHeavy | bit2 clip | bit3 inTarget (§8.1)
    std::uint64_t frameId;
};

namespace MeterFlagBits
{
inline constexpr std::uint32_t speech    = 1u << 0u;  // §8.1
inline constexpr std::uint32_t subHeavy  = 1u << 1u;  // §8.1
inline constexpr std::uint32_t clip      = 1u << 2u;  // §8.1
inline constexpr std::uint32_t inTarget  = 1u << 3u;  // §8.1
}

inline constexpr std::size_t kMeterFifoCapacity = 256;  // §8.1

/** Lock-free SPSC ring buffer carrying MeterFrame snapshots from the audio thread
    (single producer: processBlock) to the GUI thread (single consumer: 60 Hz Timer). */
class MeterFifo final
{
public:
    MeterFifo() = default;

    JUCE_DECLARE_NON_COPYABLE(MeterFifo)
    JUCE_DECLARE_NON_MOVEABLE(MeterFifo)

    /** Audio thread (producer). One call per processBlock (§8.1). If the FIFO is full,
        the oldest snapshot is discarded so the GUI always sees a fresh frame. */
    void push (const MeterFrame& frame) noexcept
    {
        if (fifo.getFreeSpace() < 1)
        {
            int start1 = 0, blockSize1 = 0, start2 = 0, blockSize2 = 0;
            fifo.prepareToRead (1, start1, blockSize1, start2, blockSize2);
            if (blockSize1 > 0)
                fifo.finishedRead (blockSize1);
            if (blockSize2 > 0)
                fifo.finishedRead (blockSize2);
        }

        writeOne (frame);
    }

    /** GUI thread (consumer). Returns false when the FIFO is empty. */
    bool pop (MeterFrame& frame) noexcept
    {
        int start1 = 0, blockSize1 = 0, start2 = 0, blockSize2 = 0;
        fifo.prepareToRead (1, start1, blockSize1, start2, blockSize2);

        if (blockSize1 == 0 && blockSize2 == 0)
            return false;

        if (blockSize1 > 0)
            frame = storage[start1];

        if (blockSize2 > 0)
            frame = storage[start2];

        fifo.finishedRead (blockSize1);
        fifo.finishedRead (blockSize2);
        return true;
    }

private:
    void writeOne (const MeterFrame& frame) noexcept
    {
        int start1 = 0, blockSize1 = 0, start2 = 0, blockSize2 = 0;
        fifo.prepareToWrite (1, start1, blockSize1, start2, blockSize2);

        if (blockSize1 > 0)
        {
            storage[start1] = frame;
            fifo.finishedWrite (blockSize1);
        }

        if (blockSize2 > 0)
        {
            storage[start2] = frame;
            fifo.finishedWrite (blockSize2);
        }
    }

    juce::AbstractFifo fifo { static_cast<int> (kMeterFifoCapacity) };
    std::array<MeterFrame, kMeterFifoCapacity> storage {};   // indices come pre-wrapped from AbstractFifo
};