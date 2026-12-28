#pragma once
// Which items (ships, soldiers) stand in which square of the map, for searches nearby. Kept as linked
// lists in flat arrays: a large map costs four bytes a square, and items move between squares
// without memory of their own.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace o1602::sim {

class SquareLists {
public:
    /// Puts `items` items into `squares` squares; `square_of(i)` names the square of the i-th.
    template <typename SquareOf>
    void rebuild(std::size_t squares, std::size_t items, SquareOf&& square_of) {
        if (m_first.size() == squares) {
            for (const std::uint32_t square : m_square_of) {
                m_first[square] = kNone;  // only the squares used last time hold anything
            }
        } else {
            m_first.assign(squares, kNone);
        }
        m_next.resize(items);
        m_square_of.resize(items);
        for (std::size_t i = items; i-- > 0;) {
            link(static_cast<std::uint32_t>(i), square_of(i));
        }
    }

    [[nodiscard]] std::size_t size() const noexcept { return m_square_of.size(); }

    void move(std::uint32_t item, std::uint32_t square) {
        if (m_square_of[item] == square) {
            return;
        }
        std::uint32_t* at = &m_first[m_square_of[item]];
        while (*at != item) {
            at = &m_next[*at];
        }
        *at = m_next[item];
        link(item, square);
    }

    /// Calls `visit(item)` for the items of a square until it returns true; whether it did. In the
    /// order of the items after rebuild(), in any order once some moved.
    template <typename Visit>
    bool any(std::size_t square, Visit&& visit) const {
        for (std::uint32_t i = m_first[square]; i != kNone; i = m_next[i]) {
            if (visit(i)) {
                return true;
            }
        }
        return false;
    }

private:
    static constexpr std::uint32_t kNone = 0xFFFF'FFFFU;

    void link(std::uint32_t item, std::uint32_t square) {
        m_next[item] = m_first[square];
        m_first[square] = item;
        m_square_of[item] = square;
    }

    std::vector<std::uint32_t> m_first;      ///< per square: its first item
    std::vector<std::uint32_t> m_next;       ///< per item: the next one of its square
    std::vector<std::uint32_t> m_square_of;  ///< per item: its square
};

}  // namespace o1602::sim
