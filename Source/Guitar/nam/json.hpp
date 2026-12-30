#pragma once
#include <stdexcept>

/*  Found before the real json.hpp when Neural Amp Modeler's engine is compiled. That library leaves it to assertions
    to notice a missing entry, and they do nothing in a release build. Here a damaged .nam file raises an error, which
    NamModel::create() turns into a message. */
#define JSON_ASSERT(condition) ((condition) ? (void) 0 : throw std::runtime_error ("damaged file"))
#include <Dependencies/nlohmann/json.hpp>
