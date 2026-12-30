// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/drawn_windows.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "o1602/assets/game_data.hpp"

namespace o1602::render {

namespace {

namespace id = assets::id;

/// Sorted by building and rotation. Doors and gateways on the ground stay dark, as on all buildings.
constexpr auto kWindows = std::to_array<DrawnWindow>({
    {id::kPirateKontor, 0, 73, 7, 4, 12},      {id::kPirateKontor, 0, -20, 32, 3, 6},
    {id::kPirateKontor, 0, -10, 36, 4, 7},     {id::kPirateKontor, 0, 7, 36, 3, 7},
    {id::kPirateKontor, 0, -24, 44, 3, 7},     {id::kPirateKontor, 1, -4, -11, 6, 13},
    {id::kPirateKontor, 1, -25, -3, 4, 6},     {id::kPirateKontor, 1, 83, 43, 4, 12},
    {id::kPirateKontor, 1, 63, 45, 6, 12},     {id::kPirateKontor, 2, 33, -25, 8, 13},
    {id::kPirateKontor, 2, -40, 35, 6, 12},    {id::kPirateKontor, 2, -12, 39, 5, 12},
    {id::kPirateKontor, 3, 0, 3, 6, 12},       {id::kPirateKontor, 3, 116, 14, 3, 6},
    {id::kPirateKontor, 3, 108, 19, 3, 6},     {id::kPirateKontor, 3, 93, 20, 4, 6},
    {id::kPirateKontor, 3, 84, 25, 3, 10},     {id::kPirateHouse1, 0, 5, -17, 3, 5},
    {id::kPirateHouse1, 0, 52, -7, 4, 6},      {id::kPirateHouse1, 0, -17, -6, 4, 6},
    {id::kPirateHouse1, 0, 0, -6, 3, 5},       {id::kPirateHouse1, 0, 10, -5, 4, 4},
    {id::kPirateHouse1, 0, 31, 5, 3, 6},       {id::kPirateHouse1, 0, 5, 9, 4, 4},
    {id::kPirateHouse1, 0, 25, 12, 4, 6},      {id::kPirateHouse1, 0, 31, 16, 3, 6},
    {id::kPirateHouse1, 0, 37, 20, 2, 5},      {id::kPirateHouse1, 0, 68, 24, 4, 6},
    {id::kPirateHouse1, 0, 29, 26, 3, 5},      {id::kPirateHouse1, 0, 51, 30, 3, 6},
    {id::kPirateHouse1, 1, 8, -8, 2, 6},       {id::kPirateHouse1, 1, 39, 16, 2, 4},
    {id::kPirateHouse1, 1, 47, 24, 2, 4},      {id::kPirateHouse1, 1, 39, 27, 2, 4},
    {id::kPirateHouse1, 1, 6, 29, 3, 6},       {id::kPirateHouse1, 1, 32, 30, 2, 4},
    {id::kPirateHouse1, 1, 19, 38, 3, 6},      {id::kPirateHouse1, 1, 43, 38, 2, 3},
    {id::kPirateHouse1, 2, 53, -6, 4, 5},      {id::kPirateHouse1, 2, -10, -1, 3, 7},
    {id::kPirateHouse1, 2, 48, 5, 3, 5},       {id::kPirateHouse1, 2, 58, 6, 4, 4},
    {id::kPirateHouse1, 2, 70, 6, 4, 6},       {id::kPirateHouse1, 2, -15, 7, 3, 6},
    {id::kPirateHouse1, 2, 78, 8, 4, 6},       {id::kPirateHouse1, 2, -10, 10, 3, 6},
    {id::kPirateHouse1, 2, -4, 14, 3, 6},      {id::kPirateHouse1, 2, 53, 19, 3, 5},
    {id::kPirateHouse1, 2, 11, 25, 4, 6},      {id::kPirateHouse1, 2, -3, 27, 3, 5},
    {id::kPirateHouse1, 3, 50, -5, 3, 6},      {id::kPirateHouse1, 3, 57, 3, 3, 5},
    {id::kPirateHouse1, 3, 50, 6, 3, 5},       {id::kPirateHouse1, 3, 42, 9, 2, 5},
    {id::kPirateHouse1, 3, 25, 20, 2, 5},      {id::kPirateHouse1, 3, 10, 21, 3, 6},
    {id::kPirateHouse1, 3, 42, 21, 3, 4},      {id::kPirateHouse1, 3, 18, 24, 3, 5},
    {id::kPirateHouse2, 0, 83, 7, 4, 7},       {id::kPirateHouse2, 0, 75, 23, 3, 5},
    {id::kPirateHouse2, 0, 56, 25, 4, 8},      {id::kPirateHouse2, 1, -3, 20, 2, 6},
    {id::kPirateHouse2, 1, 40, 22, 4, 9},      {id::kPirateHouse2, 1, 35, 27, 2, 6},
    {id::kPirateHouse2, 1, 21, 28, 2, 5},      {id::kPirateHouse2, 2, 7, 13, 4, 11},
    {id::kPirateHouse2, 2, -20, 4, 3, 7},      {id::kPirateHouse2, 3, 53, 9, 4, 4},
    {id::kPirateHouse3, 0, 67, -12, 3, 7},     {id::kPirateHouse3, 0, -6, -10, 4, 6},
    {id::kPirateHouse3, 0, 58, -8, 3, 7},      {id::kPirateHouse3, 0, -11, -4, 4, 6},
    {id::kPirateHouse3, 0, 47, 0, 4, 7},       {id::kPirateHouse3, 0, -1, 3, 4, 6},
    {id::kPirateHouse3, 0, 27, 5, 8, 12},      {id::kPirateHouse3, 0, 39, 13, 4, 6},
    {id::kPirateHouse3, 0, 47, 18, 4, 6},      {id::kPirateHouse3, 1, 6, -4, 2, 6},
    {id::kPirateHouse3, 1, 76, -1, 3, 7},      {id::kPirateHouse3, 1, 70, 2, 3, 7},
    {id::kPirateHouse3, 1, 30, 5, 3, 7},       {id::kPirateHouse3, 1, 62, 6, 3, 7},
    {id::kPirateHouse3, 1, 76, 8, 3, 8},       {id::kPirateHouse3, 1, 39, 9, 3, 8},
    {id::kPirateHouse3, 1, 56, 9, 3, 7},       {id::kPirateHouse3, 1, 70, 11, 3, 8},
    {id::kPirateHouse3, 1, 62, 15, 3, 8},      {id::kPirateHouse3, 1, 56, 18, 3, 8},
    {id::kPirateHouse3, 1, 68, 24, 4, 8},      {id::kPirateHouse3, 1, 60, 28, 4, 8},
    {id::kPirateHouse3, 1, 48, -11, 4, 7, 80}, {id::kPirateHouse3, 1, 74, -25, 4, 8, 80},
    {id::kPirateHouse3, 2, -1, -18, 4, 7, 40}, {id::kPirateHouse3, 2, 25, -5, 4, 8, 40},
    {id::kPirateHouse3, 2, -1, 6, 3, 6},       {id::kPirateHouse3, 2, 55, 7, 3, 7},
    {id::kPirateHouse3, 2, 5, 8, 4, 7},        {id::kPirateHouse3, 2, 48, 10, 3, 7},
    {id::kPirateHouse3, 2, 13, 13, 3, 6},      {id::kPirateHouse3, 2, 42, 13, 3, 7},
    {id::kPirateHouse3, 2, -1, 15, 3, 8},      {id::kPirateHouse3, 2, 19, 16, 3, 6},
    {id::kPirateHouse3, 2, 35, 16, 3, 8},      {id::kPirateHouse3, 2, 5, 18, 3, 8},
    {id::kPirateHouse3, 2, 55, 18, 3, 7},      {id::kPirateHouse3, 2, 48, 21, 3, 8},
    {id::kPirateHouse3, 2, 13, 22, 3, 8},      {id::kPirateHouse3, 2, 42, 24, 3, 8},
    {id::kPirateHouse3, 2, 19, 25, 3, 8},      {id::kPirateHouse3, 2, 35, 28, 3, 7},
    {id::kPirateHouse3, 2, 6, 31, 4, 8},       {id::kPirateHouse3, 2, 14, 35, 4, 8},
    {id::kPirateHouse3, 2, 46, 35, 3, 8},      {id::kPirateHouse3, 2, 40, 38, 3, 8},
    {id::kPirateHouse3, 3, -21, -8, 3, 8},     {id::kPirateHouse3, 3, 57, -6, 2, 6},
    {id::kPirateHouse3, 3, -14, -5, 2, 8},     {id::kPirateHouse3, 3, -8, -2, 3, 8},
    {id::kPirateHouse3, 3, -2, 1, 3, 8},       {id::kPirateHouse3, 3, 42, 1, 7, 6},
    {id::kPirateHouse3, 3, -21, 3, 3, 8},      {id::kPirateHouse3, 3, -14, 7, 2, 7},
    {id::kPirateHouse3, 3, 51, 8, 5, 5},       {id::kPirateHouse3, 3, -8, 10, 3, 8},
    {id::kPirateHouse3, 3, -2, 13, 3, 8},      {id::kPirateHouse3, 3, 36, 13, 3, 6},
    {id::kPirateHouse3, 3, -14, 20, 4, 8},     {id::kPirateHouse3, 3, -7, 23, 3, 8},
});

constexpr auto kPictureOf = [](const DrawnWindow& w) {
    return std::pair<std::uint32_t, std::uint32_t>{w.building, w.rotation};
};
static_assert(std::ranges::is_sorted(kWindows, {}, kPictureOf));

}  // namespace

std::span<const DrawnWindow> drawn_windows(std::uint32_t building, std::uint32_t rotation) noexcept {
    return std::ranges::equal_range(kWindows, std::pair{building, rotation}, {}, kPictureOf);
}

}  // namespace o1602::render
