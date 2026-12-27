// The two small types that both books use to answer questions. Everything else is separate on purpose.
#pragma once
#include <cstdint>
#include <stdexcept>

struct Quote {  // one price level
  uint32_t price;   // 4 decimals: 1234500 is $123.45
  uint32_t orders;  // how many orders wait at this price
  uint64_t shares;  // their shares together
  bool operator==(const Quote&) const = default;
};

// The message does not fit the book, for example an unknown order number. The book is left unchanged.
struct BookError : std::runtime_error {
  using runtime_error::runtime_error;
};
