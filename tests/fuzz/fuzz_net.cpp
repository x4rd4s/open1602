// SPDX-License-Identifier: GPL-3.0-or-later
// What other computers send: the messages of a multiplayer game and the search in the local network.
// A message that is understood can be sent on, and is then understood again.

#include <cstdint>
#include <cstdlib>
#include <span>

#include "o1602/net/lan.hpp"
#include "o1602/net/protocol.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span bytes(data, size);
    if (const auto message = o1602::net::decode(bytes); message && !o1602::net::decode(o1602::net::encode(*message))) {
        std::abort();
    }
    (void)o1602::net::decode_search(bytes);
    if (const auto answer = o1602::net::decode_answer(bytes);
        answer && !o1602::net::decode_answer(o1602::net::encode_answer(answer->first, answer->second))) {
        std::abort();
    }
    return 0;
}
