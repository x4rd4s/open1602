// SPDX-License-Identifier: GPL-3.0-or-later
//
// The build menu's category buttons carry the panel's shadows in their art: each casts one below
// itself, and the lower row's buttons also show the shadow of the row above. Drawn anywhere but on
// the panel (the quick build menu) those shadows have to go.
#pragma once

#include <cstdint>
#include <vector>

namespace o1602::render {

/// Clears the shadows baked into an interface sprite, RGBA8 of `width` x `height`, in place:
/// pixels of the shadows' colours (the panel's ground darkened) reached from outside the picture
/// through such pixels only, so that the picture's own dark parts inside its light outline stay;
/// then shadow pixels left at the edge (two sides open) and loose pieces of fewer than 12 pixels.
/// shortcut: the colours are those of the original's palette; true colour art with other shadow
/// colours keeps its shadows, add theirs when such art needs it.
void clear_baked_shadow(std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t height);

}  // namespace o1602::render
