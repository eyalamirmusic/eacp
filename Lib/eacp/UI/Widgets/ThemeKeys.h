#pragma once

#include "Theme.h"

namespace eacp::UI::ThemeKeys
{
inline constexpr ColourKey background {"background"};
inline constexpr ColourKey panel {"panel"};
inline constexpr ColourKey outline {"outline"};
inline constexpr ColourKey text {"text"};
inline constexpr ColourKey dimText {"dimText"};
inline constexpr ColourKey accent {"accent"};
inline constexpr ColourKey accentDim {"accentDim"};

// Text on an accent fill.
inline constexpr ColourKey accentText {"accentText"};

inline constexpr ColourKey hover {"hover"};
inline constexpr ColourKey pressed {"pressed"};

// Set on the host as ComponentHost::setFont would.
inline constexpr FontKey font {"font"};

// Per widget. Some are unset in defaultTheme() and fall back to a role above.
inline constexpr NumberKey buttonCorner {"button.cornerRadius"};
inline constexpr NumberKey checkboxCorner {"checkbox.cornerRadius"};

// Unset, the fill is the accent and the tick the background.
inline constexpr ColourKey checkboxTickedFill {"checkbox.tickedFill"};
inline constexpr ColourKey checkboxTick {"checkbox.tick"};
inline constexpr NumberKey comboBoxCorner {"comboBox.cornerRadius"};
inline constexpr ColourKey comboBoxHighlight {"comboBox.highlight"};
inline constexpr NumberKey sliderCorner {"slider.cornerRadius"};
inline constexpr NumberKey tabCorner {"tabs.cornerRadius"};
inline constexpr NumberKey textEditorCorner {"textEditor.cornerRadius"};
} // namespace eacp::UI::ThemeKeys
