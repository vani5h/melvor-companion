#pragma once
#include "game_activity.hpp"
#include <memory>

namespace companion {
struct MoneyBreakdown {
    double raw_gp{}, items{}, rare_items{}, byproducts{}, supplies{};
    double net() const { return raw_gp+items+rare_items+byproducts-supplies; }
};
struct ConsumableEstimate {
    std::wstring name;
    double gp_per_hour{}, used_per_hour{};
    long long owned{};
};
struct FishingBaitEstimate {
    std::wstring name;
    double used_per_hour{};
    long long stock{};
};
struct MoneyMethod {
    std::wstring name, skill;
    double gp_per_hour{};
    std::optional<long long> batches;
    double net_per_batch{}, seconds_per_batch{};
    std::wstring detail;
    double initial_seconds{}; // extra time to start the first cycle
    MoneyBreakdown breakdown; // expected GP per cycle, before conversion to GP/hour
    std::vector<ConsumableEstimate> consumables;
    std::optional<FishingBaitEstimate> bait;
    bool renewable{true}; // false when a supply it spends cannot be produced by any recipe or gathering action
    double total_seconds() const { return batches ? *batches*seconds_per_batch+initial_seconds : 0; }
    // Cannot be repeated for long: its stock is all there will be, so an hourly rate would mislead.
    bool one_off() const { return batches && !renewable && total_seconds()<3600; }
};

struct MoneyRanking {
    std::wstring character;
    std::vector<MoneyMethod> crafting, gathering;
};
MoneyRanking rank_money_methods(const std::filesystem::path& game, const ProgressSnapshot& save);
}
