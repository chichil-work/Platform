#pragma once

namespace platform::storage::detail {

// Набор лямбд для std::visit, по одной на каждый вариант.
template <typename... Actions> struct Overloaded : Actions... {
    using Actions::operator()...;
};
template <typename... Actions> Overloaded(Actions...) -> Overloaded<Actions...>;

} // namespace platform::storage::detail
