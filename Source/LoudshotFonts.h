// Spec refs: §0.9-B4 (embedded typography only: Space Grotesk UI + JetBrains Mono numerals,
//            OFL notice shown in the About box). System fonts forbidden for visible text.
// LOUDSHOT_HAS_FONTS is defined by CMake only for targets that embed Assets/Fonts via
// juce_add_binary_data; console harnesses (no GUI at runtime) fall back so they still compile.
#pragma once

#include <JuceHeader.h>

namespace LoudshotFonts
{
namespace detail
{
#if defined(LOUDSHOT_HAS_FONTS)
#include "BinaryData.h"
#endif

// Match the JUCE-generated resource name for an embedded font by case-insensitive substring.
inline bool findResource (const char* snippet, juce::MemoryBlock& dest)
{
#if defined(LOUDSHOT_HAS_FONTS)
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        juce::String name (BinaryData::namedResourceList[i]);
        if (name.containsIgnoreCase (snippet))
        {
            int size = 0;
            if (auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
            {
                dest.setSize ((std::size_t) size);
                dest.copyFrom (data, 0, (std::size_t) size);
                return true;
            }
        }
    }
#endif
    juce::ignoreUnused (snippet, dest);
    return false;
}

inline juce::Font load (const char* snippet, float height, bool bold)
{
    juce::MemoryBlock fontData;
    if (findResource (snippet, fontData))
    {
        auto typeface = juce::Typeface::createSystemTypefaceFor (fontData.getData(), fontData.getSize());
        if (typeface != nullptr)
        {
            auto font = juce::Font (juce::FontOptions (std::move (typeface)).withHeight (height));
            return bold ? font.boldened() : font;
        }
    }
    // §0.9-B4 fallback (only reachable on targets without the embedded data, e.g. harnesses).
    auto fallback = juce::Font (juce::FontOptions (height));
    return bold ? fallback.boldened() : fallback;
}
}   // namespace detail

/** Space Grotesk UI font (OFL). Falls back on harnesses without embedded data. */
inline juce::Font ui (float height, bool bold = false)
{
    return detail::load (bold ? "spacegroteskbold" : "spacegroteskregular", height, bold);
}

/** JetBrains Mono font (OFL) - all numeric metering per §0.9-B4. */
inline juce::Font mono (float height, bool bold = false)
{
    return detail::load (bold ? "jetbrainsmonobold" : "jetbrainsmonoregular", height, bold);
}
}   // namespace LoudshotFonts