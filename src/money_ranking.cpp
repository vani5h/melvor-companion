#include "money_ranking.hpp"
#include "game_catalog.hpp"
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace companion {
namespace {
using namespace winrt::Windows::Data::Json;

using Prices = std::map<std::wstring,double>;
std::wstring str(const JsonObject& obj, const wchar_t* key) {
    return std::wstring(obj.GetNamedString(key));
}
std::optional<bool> reaches_skill_level(const JsonObject& data,const ProgressSnapshot& save) {
    const auto component=data.GetNamedObject(L"Component");
    const auto id=str(component,L"Entity");
    if (!id.starts_with(L"MelvorBase:") || str(component,L"Component")!=L"Experience") return std::nullopt;
    const auto skill=save.skills.find(id.substr(11));
    if (skill==save.skills.end()) return std::nullopt;
    return skill->second.level>=data.GetNamedNumber(L"Level");
}

bool in_list(const std::vector<std::wstring>& ids,const std::wstring& id) {
    return std::find(ids.begin(),ids.end(),id)!=ids.end();
}

// Anything the save cannot confirm counts as not unlocked, so a method is never listed on a guess.
// Requirements with IsOr (alternatives) and quest steps are not understood and also fail.
bool requirement_met(const JsonObject& req,const ProgressSnapshot& save,std::wstring_view mining_log) {
    const auto type=str(req,L"Type");
    const auto data=req.GetNamedObject(L"Data");
    if (data.GetNamedBoolean(L"IsOr",false)) return false;
    if (type==L"MelvorBase:Level") return reaches_skill_level(data,save).value_or(false);
    if (type==L"MelvorBase:ToolbeltItemEquipped") {
        const auto component=data.GetNamedObject(L"Component");
        const auto entity=str(component,L"Entity"), item=str(data,L"Item");
        if (str(component,L"Component")!=L"Toolbelt" || data.GetNamedNumber(L"Quantity")!=1) return false;
        // Sightings logs are spent as the method runs, so owning one is what the ranking models.
        if (!mining_log.empty() && entity==L"MelvorBase:Mining" && item==mining_log) return true;
        const auto belt=save.toolbelts.find(entity);
        return belt!=save.toolbelts.end() && in_list(belt->second,item);
    }
    if (type==L"MelvorBase:MasteryGuildRank")
        return save.guild_read && save.guild_ranks.contains(str(data,L"Rank"));
    if (type==L"MelvorBase:AstrologyMajorNodeUnlocked")
        return in_list(save.astrology_nodes,str(data,L"MajorNode"));
    if (type==L"MelvorBase:ShopPurchase" && save.shop_purchases_read) {
        const auto bought=save.shop_purchases.find(str(data,L"ShopPurchase"));
        return bought!=save.shop_purchases.end() && bought->second>=data.GetNamedNumber(L"Amount");
    }
    return false;
}

bool requirements_met(const JsonObject& obj, const ProgressSnapshot& save,std::wstring_view mining_log={}) {
    for (auto key : {L"Requirements",L"DisplayRequirements",L"UnlockRequirements"}) {
        auto field=obj.GetNamedValue(key,nullptr);
        if (!field || field.ValueType()==JsonValueType::Null) continue;
        for (auto element : field.GetArray())
            if (!requirement_met(element.GetObject(),save,mining_log)) return false;
    }
    return true;
}

double product_value(const JsonObject& product, const Prices& prices, double chance) {
    return prices.at(str(product,L"Item")) * product.GetNamedNumber(L"Quantity") * chance;
}
double midpoint(const JsonObject& obj, const wchar_t* low, const wchar_t* high) {
    return (obj.GetNamedNumber(low)+obj.GetNamedNumber(high))/2;
}

double weighted_drops(const JsonArray& table,const Prices& prices,double multiplier=1) {
    double value=0, total_weight=0;
    for (auto entry : table) {
        const auto drop=entry.GetObject();
        const double weight=drop.GetNamedNumber(L"Weight");
        const double low=drop.GetNamedNumber(L"MinQuantity"), high=drop.GetNamedNumber(L"MaxQuantity");
        double quantity=0;
        for (double roll=low; roll<=high; ++roll) quantity+=std::floor(roll*multiplier);
        value+=weight*quantity/(high-low+1)*prices.at(str(drop,L"Item"));
        total_weight+=weight;
    }
    return total_weight>0 ? value/total_weight : 0;
}

std::set<std::wstring> configured_ids(const JsonObject& config,const wchar_t* key) {
    std::set<std::wstring> ids;
    for (auto value : config.GetNamedArray(key)) ids.insert(str(value.GetObject(),L"Id"));
    return ids;
}

// Keep the active modifier objects until evaluating a particular target. A bonus
// can be limited to one location, recipe or target type.
struct BonusSource {
    JsonObject bonuses;
    int count;
    std::wstring slot;
};
using ActiveBonuses = std::vector<BonusSource>;

bool is_consumable(const JsonObject& tool) {
    const auto events=tool.GetNamedValue(L"ConsumesOn",nullptr);
    return events && events.ValueType()==JsonValueType::Array && events.GetArray().Size()>0;
}

long long owned_toolbelt_item(const ProgressSnapshot& save,const std::wstring& entity,const std::wstring& id) {
    long long count=0;
    auto belt=save.toolbelt_stock.find(entity);
    if (belt!=save.toolbelt_stock.end()) {
        auto equipped=belt->second.find(id);
        if (equipped!=belt->second.end()) count+=equipped->second;
    }
    if (save.bank_read) {
        auto banked=save.bank_ids.find(id);
        if (banked!=save.bank_ids.end()) count+=banked->second;
    }
    return count;
}

// A modifier that scales with a skill level is stored per level. Multiply it out once so
// the rest of the ranking can treat it like any flat bonus. Other scaling stays unmodelled.
JsonObject with_level_scaling(const JsonObject& bonuses,const ProgressSnapshot& save) {
    const auto field=bonuses.GetNamedValue(L"Component",nullptr);
    if (!field || field.ValueType()!=JsonValueType::Array) return bonuses;
    const auto mods=field.GetArray();
    const auto by_level=[](const JsonObject& mod) {
        const auto scaling=mod.GetNamedValue(L"Scaling",nullptr);
        return scaling && scaling.ValueType()==JsonValueType::Object &&
               str(scaling.GetObject(),L"Type")==L"MelvorBase:Level";
    };
    if (std::none_of(begin(mods),end(mods),[&](const auto& mod) { return by_level(mod.GetObject()); }))
        return bonuses;
    JsonObject copy=JsonObject::Parse(bonuses.Stringify()); // never edit the shared catalog
    for (auto value : copy.GetNamedArray(L"Component")) {
        auto mod=value.GetObject();
        if (!by_level(mod)) continue;
        const auto skill=str(mod.GetNamedObject(L"Scaling").GetNamedObject(L"Data").GetNamedObject(L"Experience"),L"Entity");
        const auto level=save.skills.find(skill.substr(std::wstring_view(L"MelvorBase:").size()));
        if (level==save.skills.end()) { mod.SetNamedValue(L"Value",JsonValue::CreateNumberValue(0)); continue; }
        mod.SetNamedValue(L"Value",JsonValue::CreateNumberValue(mod.GetNamedNumber(L"Value")*level->second.level));
        mod.SetNamedValue(L"Scaling",JsonValue::CreateNullValue());
    }
    return copy;
}

ActiveBonuses skill_bonuses(const JsonObject& objects,const JsonObject& config,const ProgressSnapshot& save,
                            const std::wstring& entity) {
    const auto belt=save.toolbelts.find(entity);
    ActiveBonuses bonuses;
    auto add=[&](const JsonObject& source,int count=1,std::wstring slot={}) {
        auto value=source.GetNamedValue(L"Bonuses",nullptr);
        if (value && value.ValueType()==JsonValueType::Object)
            bonuses.push_back({with_level_scaling(value.GetObject(),save),count,std::move(slot)});
    };
    auto contains=[](const auto& ids,const std::wstring& id) {
        return std::find(ids.begin(),ids.end(),id)!=ids.end();
    };
    for (auto value : objects.GetNamedArray(L"Item")) {
        auto item=value.GetObject();
        const auto id=L"MelvorBase:"+str(item,L"Id");
        const bool belted=belt!=save.toolbelts.end() && contains(belt->second,id);
        const bool worn=contains(save.worn_gear,id);
        if (!belted && !worn) continue;
        auto capabilities=item.GetNamedObject(L"Capabilities");
        if (belted && capabilities.HasKey(L"MelvorBase:Toolbelt")) {
            const auto tool=capabilities.GetNamedObject(L"MelvorBase:Toolbelt");
            if (!is_consumable(tool)) add(tool,1,str(tool,L"FitsInSlot"));
        }
        if (worn && capabilities.HasKey(L"MelvorBase:Equipment")) {
            auto equipment=capabilities.GetNamedObject(L"MelvorBase:Equipment");
            auto bonus=equipment.GetNamedValue(L"Bonuses",nullptr);
            if (bonus && bonus.ValueType()==JsonValueType::Object) {
                auto modifiers=bonus.GetObject().GetNamedValue(L"Modifiers",nullptr);
                if (modifiers && modifiers.ValueType()==JsonValueType::Object)
                    bonuses.push_back({modifiers.GetObject(),1,{}});
                else bonuses.push_back({bonus.GetObject(),1,{}});
            }
        }
    }
    for (auto value : objects.GetNamedArray(L"Pet")) {
        auto pet=value.GetObject();
        if (contains(save.unlocked_pets,L"MelvorBase:"+str(pet,L"Id"))) add(pet);
    }
    for (auto value : objects.GetNamedArray(L"AstrologyNode")) {
        auto node=value.GetObject();
        if (contains(save.astrology_nodes,L"MelvorBase:"+str(node,L"Id"))) add(node);
    }
    for (auto value : objects.GetNamedArray(L"ShopPurchase")) {
        auto purchase=value.GetObject();
        auto bought=save.shop_purchases.find(L"MelvorBase:"+str(purchase,L"Id"));
        if (bought!=save.shop_purchases.end()) add(purchase.GetNamedObject(L"Provides"),bought->second);
    }
    // Mastery Guild ranks of this skill, each giving its bonus once the rank is reached.
    const auto guild=config.HasKey(L"MasteryGuildBonuses") ? configured_ids(config,L"MasteryGuildBonuses") : std::set<std::wstring>{};
    for (auto value : objects.GetNamedArray(L"MasteryGuildBonus")) {
        auto bonus=value.GetObject();
        if (!guild.contains(L"MelvorBase:"+str(bonus,L"Id")) || !requirements_met(bonus,save)) continue;
        const auto rewards=bonus.GetNamedValue(L"Rewards",nullptr);
        if (rewards && rewards.ValueType()==JsonValueType::Object) add(rewards.GetObject());
    }
    // Wearing enough pieces of a set adds the set's bonus.
    for (auto value : objects.GetNamedArray(L"EquipmentSetBonus")) {
        auto set=value.GetObject();
        int worn=0;
        for (auto piece : set.GetNamedArray(L"Items")) worn+=in_list(save.worn_gear,std::wstring(piece.GetString()));
        for (auto tier : set.GetNamedArray(L"Bonuses")) {
            auto entry=tier.GetObject();
            if (worn>=entry.GetNamedNumber(L"ItemCount"))
                bonuses.push_back({with_level_scaling(entry.GetNamedObject(L"Modifiers"),save),1,{}});
        }
    }
    return bonuses;
}

struct ActionStats {
    std::map<std::wstring,double,std::less<>> values;
    double operator()(std::wstring_view name) const {
        const auto it=values.find(name);
        return it==values.end() ? 0 : it->second;
    }
};

double probability(double value) { return std::clamp(value,0.0,1.0); }

ActionStats target_bonuses(const ActiveBonuses& active,const JsonObject& recipe,
                          const std::wstring& entity,const std::wstring& stats_type,std::wstring_view item={}) {
    ActionStats stats;
    const std::wstring_view component_name=stats_type==L"MelvorBase:Toolbelt" ? L"Toolbelt"
        : stats_type==L"MelvorBase:FishingBait" ? L"BaitComponent" : L"Action";
    for (const auto& source : active) {
        const auto& bonuses=source.bonuses;
        const int count=source.count;
        auto global=bonuses.GetNamedValue(L"Global",nullptr);
        if (global && global.ValueType()==JsonValueType::Array) {
            for (auto value : global.GetArray()) {
                auto mod=value.GetObject();
                if (str(mod,L"StatGroup")==L"GlobalPercentActionInterval" &&
                    mod.GetNamedValue(L"Condition").ValueType()==JsonValueType::Null &&
                    mod.GetNamedValue(L"Scaling").ValueType()==JsonValueType::Null) {
                    for (auto key : {L"PercentInterval",L"PercentMinInterval",L"PercentMaxInterval"})
                        stats.values[key]+=mod.GetNamedNumber(L"Value")*count;
                }
            }
        }
        auto mods=bonuses.GetNamedValue(L"Component",nullptr);
        if (!mods || mods.ValueType()!=JsonValueType::Array) continue;
        for (auto value : mods.GetArray()) {
            auto mod=value.GetObject();
            auto stat=mod.GetNamedObject(L"Stat");
            if (str(stat,L"StatsType")!=stats_type ||
                mod.GetNamedValue(L"Condition").ValueType()!=JsonValueType::Null ||
                mod.GetNamedValue(L"Scaling").ValueType()!=JsonValueType::Null ||
                mod.GetNamedValue(L"FromContext").ValueType()!=JsonValueType::Null) continue;
            auto context=mod.GetNamedObject(L"LocalContext");
            auto component=context.GetNamedObject(L"Component");
            if (str(component,L"Entity")!=entity || str(component,L"Component")!=component_name) continue;
            bool matches=true;
            for (auto entry : context) {
                const auto key=entry.Key();
                const auto filter=entry.Value();
                if (key==L"Component" || filter.ValueType()==JsonValueType::Null) continue;
                const std::wstring field(key);
                if (field==L"Item") matches &= std::wstring(filter.GetString())==item;
                else if (field==L"Recipe" || field==L"Animal") matches &= std::wstring(filter.GetString())==L"MelvorBase:"+str(recipe,L"Id");
                else {
                    auto actual=recipe.GetNamedValue(field,nullptr);
                    if (actual && actual.ValueType()==JsonValueType::String && filter.ValueType()==JsonValueType::String)
                        matches &= actual.GetString()==filter.GetString();
                    else matches=false;
                }
            }
            if (matches) stats.values[str(stat,L"Name")]+=mod.GetNamedNumber(L"Value")*count;
        }
    }
    return stats;
}

struct OwnedBoost {
    std::wstring id, name;
    long long stock;
    double cost_per_use;
    JsonArray events;
    ActiveBonuses active;
};

std::vector<OwnedBoost> owned_boosts(const JsonObject& objects,const JsonObject& config,
                                     const ProgressSnapshot& save,const std::wstring& entity,
                                     const Prices& prices,const ActiveBonuses& active) {
    const auto slots=configured_ids(config,L"ToolbeltSlots");
    std::map<std::wstring,int> allowed;
    for (auto value : objects.GetNamedArray(L"ToolbeltSlot")) {
        auto slot=value.GetObject();
        if (slots.contains(L"MelvorBase:"+str(slot,L"Id")) && requirements_met(slot,save))
            ++allowed[str(slot,L"FitsType")];
    }
    std::vector<OwnedBoost> boosts;
    for (auto value : objects.GetNamedArray(L"Item")) {
        auto item=value.GetObject();
        auto id=L"MelvorBase:"+str(item,L"Id");
        const auto stock=owned_toolbelt_item(save,entity,id);
        if (stock<=0) continue;
        auto caps=item.GetNamedValue(L"Capabilities",nullptr);
        if (!caps || caps.ValueType()!=JsonValueType::Object || !caps.GetObject().HasKey(L"MelvorBase:Toolbelt")) continue;
        const auto tool=caps.GetObject().GetNamedObject(L"MelvorBase:Toolbelt");
        if (!is_consumable(tool) || !requirements_met(tool,save)) continue;
        auto slot=str(tool,L"FitsInSlot");
        const auto available=allowed.find(slot);
        if (available==allowed.end()) continue;
        // The catalog identifies potions by their skill's potion slot.
        const bool potion=slot.ends_with(L"Potion");
        const auto price=prices.find(id);
        if (!potion && price==prices.end()) continue;
        auto modifiers=tool.GetNamedValue(L"Bonuses",nullptr);
        if (!modifiers || modifiers.ValueType()!=JsonValueType::Object) continue;
        const auto bonus=modifiers.GetObject();
        if (bonus.GetNamedArray(L"Component").Size()==0 && bonus.GetNamedArray(L"Global").Size()==0) continue;
        auto adjusted=active;
        const auto occupied=std::ranges::count(adjusted,slot,&BonusSource::slot);
        if (occupied>=available->second) {
            if (occupied!=1) continue;
            std::erase_if(adjusted,[&](const auto& source){return source.slot==slot;});
        }
        adjusted.push_back({bonus,1,slot});
        const auto name=str(item.GetNamedObject(L"DisplayName"),L"Singular");
        boosts.push_back({id,name,stock,potion ? 0.0 : price->second,tool.GetNamedArray(L"ConsumesOn"),std::move(adjusted)});
    }
    return boosts;
}

using EventRates=std::map<std::wstring_view,double>;
struct RatedCycle {
    MoneyMethod method;
    EventRates events;
    int recipe_steps{};
};

double uses_per_cycle(const OwnedBoost& boost,const JsonObject& recipe,const std::wstring& entity,const RatedCycle& cycle) {
    double uses=0;
    for (auto value : boost.events) {
        const auto event=value.GetObject();
        const auto type=str(event,L"Type");
        const auto rate=cycle.events.find(type);
        if (rate==cycle.events.end() || rate->second<=0) continue;
        const auto data=event.GetNamedObject(L"Data");
        const auto component=data.GetNamedObject(L"Component");
        if (str(component,L"Entity")!=entity ||
            str(component,L"Component")!=(type==L"MelvorBase:GainExperience" ? L"Experience" : L"Action")) continue;
        bool matches=true;
        for (auto entry : data) {
            const std::wstring key(entry.Key());
            const auto filter=entry.Value();
            if (key==L"Component" || key==L"Chance" || filter.ValueType()==JsonValueType::Null) continue;
            if (key==L"Recipe") matches &= std::wstring(filter.GetString())==L"MelvorBase:"+str(recipe,L"Id");
            else if (key==L"Category" || key==L"Location" || key==L"Subcategory" || key==L"RecipeType") {
                auto actual=recipe.GetNamedValue(key,nullptr);
                matches &= actual && actual.ValueType()==JsonValueType::String && actual.GetString()==filter.GetString();
            } else if (key==L"MinRecipeSteps") matches &= cycle.recipe_steps>=filter.GetNumber();
            else if (key==L"SuccessfulActionOnly" || key==L"FailedActionOnly") matches &= !filter.GetBoolean();
            else matches=false;
        }
        if (matches) {
            auto chance=data.GetNamedValue(L"Chance",nullptr);
            uses+=rate->second*(chance && chance.ValueType()==JsonValueType::Number ? probability(chance.GetNumber()) : 1);
        }
    }
    const auto stats=target_bonuses(boost.active,recipe,entity,L"MelvorBase:Toolbelt",boost.id);
    return uses*(1-probability(stats(L"PreservationChance")));
}

template<class Evaluate>
void add_boost_estimates(RatedCycle& base,const std::vector<OwnedBoost>& boosts,
                         const JsonObject& recipe,const std::wstring& entity,Evaluate evaluate) {
    for (const auto& boost : boosts) {
        auto boosted=evaluate(boost.active);
        if (!boosted) continue;
        const double used=uses_per_cycle(boost,recipe,entity,*boosted)*3600/boosted->method.seconds_per_batch;
        const double gp=boosted->method.gp_per_hour-used*boost.cost_per_use;
        if (used<=0 || std::abs(boosted->method.gp_per_hour-base.method.gp_per_hour)<0.5) continue;
        base.method.consumables.push_back({boost.name,gp,used,boost.stock});
    }
    std::sort(base.method.consumables.begin(),base.method.consumables.end(),
              [](const auto& a,const auto& b){return a.gp_per_hour>b.gp_per_hour;});
    if (base.method.consumables.size()>3) base.method.consumables.resize(3);
}

// Special catches roll rarest first, stopping at the first successful roll.
MoneyBreakdown fishing_value(const JsonObject& recipe, const Prices& prices,const ActionStats& stat) {
    const double fish=probability((recipe.GetNamedNumber(L"FishChance")+stat(L"FlatFishChance"))*(1+stat(L"IncreasedFishChance")));
    const double chance=fish+(1-fish)*probability(stat(L"JunkRerollChance"));
    MoneyBreakdown value;
    const double doubled=1+probability(stat(L"DoublingChance"));
    value.items=chance*weighted_drops(recipe.GetNamedArray(L"RandomProducts"),prices)*doubled;
    const double junk_price=prices.at(str(recipe,L"JunkItem"));
    if (const double conversion=stat(L"JunkToGP"); conversion>0) {
        const double coins=junk_price*conversion;
        // The wallet receives whole GP after the catch quantity is doubled.
        value.raw_gp=(1-chance)*std::lerp(std::floor(coins),std::floor(2*coins),doubled-1);
    } else value.byproducts=(1-chance)*junk_price*doubled;
    std::vector<std::pair<double,double>> specials;
    for (auto entry : recipe.GetNamedArray(L"SpecialProducts")) {
        auto drop=entry.GetObject();
        specials.emplace_back(drop.GetNamedNumber(L"Chance"),product_value(drop,prices,1));
    }
    std::stable_sort(specials.begin(),specials.end(),[](auto a,auto b){return a.first<b.first;});
    double remaining=1, special_value=0;
    for (auto [base_chance,worth] : specials) {
        double chance_of_drop=probability(base_chance*(1+stat(L"IncreasedSpecialProductChance"))+stat(L"FlatSpecialProductChance"));
        special_value+=remaining*chance_of_drop*worth;
        remaining*=1-chance_of_drop;
    }
    value.rare_items=special_value*(1+(1-remaining)*probability(stat(L"SecondSpecialItemChance")))*doubled;
    return value;
}

double timed_ms(double base,double flat,double percent) {
    constexpr double tick=1000.0/60;
    return std::max(1.0,std::nearbyint(std::floor(base*(1+percent)+flat)/tick))*tick;
}

// A successful skip advances two steps unless only one step remains.
double expected_steps(int steps,double skip) {
    double previous=0, current=1;
    for (int i=2; i<=steps; ++i) {
        const double next=1+(1-skip)*current+skip*previous;
        previous=current;
        current=next;
    }
    return current;
}

double tree_hits(int health,const ActionStats& stat) {
    const double instant=probability(stat(L"InstantCutChance"));
    const double weak=probability(stat(L"WeakSpotChance"));
    const double twice=probability(stat(L"DoubleDamageChance"));
    const int weak_damage=3+health/10;
    std::vector<double> hits(static_cast<size_t>(health)+1);
    for (int left=1; left<=health; ++left) {
        auto after=[&](int damage) { return hits[std::max(0,left-damage)]; };
        hits[left]=1+(1-instant)*((1-weak)*((1-twice)*after(1)+twice*after(2))+
                                  weak*((1-twice)*after(weak_damage)+twice*after(2*weak_damage)));
    }
    return hits.back();
}

void add_thieving(const JsonObject& objects,const JsonObject& config,const ProgressSnapshot& save,
                  const Prices& prices,std::vector<MoneyMethod>& methods) {
    const auto recipes=configured_ids(config,L"Recipes");
    const auto categories=configured_ids(config,L"Categories");
    const std::wstring entity=L"MelvorBase:Thieving";
    const auto active=skill_bonuses(objects,config,save,entity);
    const auto boosts=owned_boosts(objects,config,save,entity,prices,active);
    std::set<std::wstring> available;
    for (auto value : objects.GetNamedArray(L"ThievingLocation")) {
        auto location=value.GetObject();
        auto id=L"MelvorBase:"+str(location,L"Id");
        if (categories.contains(id) && requirements_met(location,save)) available.insert(std::move(id));
    }
    for (auto definition : objects.GetNamedArray(L"ThievingRecipe")) {
        auto recipe=definition.GetObject();
        auto type=str(recipe,L"RecipeType");
        if ((type!=L"MelvorBase:NPC" && type!=L"MelvorBase:Stall") ||
            !recipes.contains(L"MelvorBase:"+str(recipe,L"Id")) ||
            !available.contains(str(recipe,L"Category")) || !requirements_met(recipe,save)) continue;
        auto access=recipe.GetNamedValue(L"AccessRequirements");
        if (access.ValueType()!=JsonValueType::Null && access.GetArray().Size()) continue;
        try {
            auto evaluate=[&](const ActiveBonuses& bonuses) -> std::optional<RatedCycle> {
                const auto stat=target_bonuses(bonuses,recipe,entity,L"MelvorBase:ThievingAction");
                const double stealth=std::max(0.0,std::floor((save.skills.at(L"Thieving").level+stat(L"FlatStealth"))*(1+stat(L"PercentStealth"))));
                const double perception=std::max(0.0,std::floor((recipe.GetNamedNumber(L"Perception")+stat(L"FlatPerception"))*(1+stat(L"PercentPerception"))));
                const double success=std::min(1.0,(100+stealth)/(100+perception));
                const double stages=std::max(1.0,recipe.GetNamedNumber(L"Stages")+std::trunc(stat(L"FlatStages")));
                const double skip=probability(stat(L"SkipStageChance"));
                const double wins=expected_steps(static_cast<int>(stages),skip);
                constexpr double base_stun_ms=2000;
                const double interval=std::max(1.0,std::floor(recipe.GetNamedNumber(L"BaseInterval")*(1+stat(L"PercentInterval"))+stat(L"FlatInterval")));
                const double stun=std::max(0.0,(base_stun_ms+stat(L"FlatStunInterval"))*(1+stat(L"PercentStunInterval")))*
                    (1-probability(stat(L"StunAvoidanceChance")));
                const double ms=wins*(interval+(1-success)*stun)/success;
                const double fortune=std::max(0.0,1+(stat(L"FlatFortune")+(success<1 ? stat(L"FlatFortuneUnderSuccess") : 0))/100);
                const double item_multiplier=1+probability(stat(L"DoublingChance"));
                MoneyBreakdown value;
                value.items=wins*item_multiplier*probability(recipe.GetNamedNumber(L"BaseCommonLootChance")*(1+stat(L"PercentCommonLootChance")))*
                    weighted_drops(recipe.GetNamedArray(L"CommonDropTable"),prices,fortune);
                value.items+=item_multiplier*weighted_drops(recipe.GetNamedArray(L"CompletionDropTable"),prices,fortune);
                value.rare_items=wins*item_multiplier*probability(recipe.GetNamedNumber(L"BaseRareLootChance")*(1+stat(L"PercentRareLootChance")))*
                    weighted_drops(recipe.GetNamedArray(L"RareDropTable"),prices,fortune);
                auto reward=recipe.GetNamedValue(L"CurrencyReward");
                if (reward.ValueType()==JsonValueType::Object && str(reward.GetObject(),L"Currency")==L"MelvorBase:GoldPieces") {
                    auto amount=[&](const wchar_t* key) {
                        return std::max(0.0,std::floor((reward.GetObject().GetNamedNumber(key)+stat(L"FlatCurrencyReward"))*
                            (1+stat(L"PercentCurrencyReward"))));
                    };
                    value.raw_gp=wins*probability(recipe.GetNamedNumber(L"BaseCurrencyLootChance")*(1+stat(L"PercentCurrencyLootChance")))*
                        (amount(L"MinQuantity")+amount(L"MaxQuantity"))/2;
                }
                const double net=value.net();
                const bool risk=success<1 && recipe.GetNamedNumber(L"Damage")>0 && stat(L"DamageAvoidanceChance")<1;
                if (ms<=0) return std::nullopt;
                return RatedCycle{{str(recipe,L"DisplayName"),L"Thieving",3600000*net/ms,{},net,ms/1000,
                                    risk ? L"Death risk · before food" : L"",0,value},
                                   {{L"MelvorBase:ThievingActionPerformed",wins/success}}};
            };
            auto base=evaluate(active);
            if (base && base->method.gp_per_hour>0) {
                add_boost_estimates(*base,boosts,recipe,entity,evaluate);
                methods.push_back(std::move(base->method));
            }
        } catch (const std::out_of_range&) {}
    }
}

// The mean of two independent uniform size rolls has a triangular distribution.
double mean_hunting_quantity(double quantity,int multiplier) {
    if (quantity<=0) return 0;
    double mean=multiplier;
    for (int units=multiplier+1; units<=quantity*1.3*multiplier; ++units) {
        const double threshold=std::clamp((units/(quantity*multiplier)-0.5)/0.8,0.0,1.0);
        const double upper=1-threshold;
        mean+=threshold<0.5 ? 1-2*threshold*threshold : 2*upper*upper;
    }
    return mean;
}

void add_hunting(const JsonObject& objects,const JsonObject& config,const ProgressSnapshot& save,
                 const Prices& prices,std::vector<MoneyMethod>& methods) {
    if (!save.bank_read) return;
    const auto animals=configured_ids(config,L"Animals");
    const auto locations=configured_ids(config,L"Locations");
    const auto tools=configured_ids(config,L"Tools"); // Hunting's built-in tool types
    std::map<std::wstring,double> survey_times;
    for (auto value : objects.GetNamedArray(L"HuntingLocation")) {
        auto location=value.GetObject();
        auto id=L"MelvorBase:"+str(location,L"Id");
        if (locations.contains(id) && requirements_met(location,save))
            survey_times.emplace(std::move(id),location.GetNamedNumber(L"BaseSurveyInterval"));
    }
    const auto skill_active=skill_bonuses(objects,config,save,L"MelvorBase:Hunting");
    const std::wstring entity=L"MelvorBase:Hunting";
    const auto boosts=owned_boosts(objects,config,save,entity,prices,skill_active);
    struct Trap { std::wstring name; long long stock; double price; IJsonValue bonuses; };
    std::multimap<std::wstring,Trap> traps;
    for (auto value : objects.GetNamedArray(L"Item")) {
        auto item=value.GetObject();
        auto id=L"MelvorBase:"+str(item,L"Id");
        auto stock=save.bank_ids.find(id);
        if (stock==save.bank_ids.end() || stock->second<=0 || !prices.contains(id)) continue;
        auto caps=item.GetNamedValue(L"Capabilities");
        if (caps.ValueType()!=JsonValueType::Object || !caps.GetObject().HasKey(L"MelvorBase:HuntingTrap")) continue;
        auto trap=caps.GetObject().GetNamedObject(L"MelvorBase:HuntingTrap");
        traps.emplace(str(trap,L"TrapType"),Trap{readable_name(id),stock->second,prices.at(id),trap.GetNamedValue(L"TrapBonuses",nullptr)});
    }
    for (auto definition : objects.GetNamedArray(L"HuntingAnimal")) {
        auto animal=definition.GetObject();
        auto survey=survey_times.find(str(animal,L"Location"));
        if (!animals.contains(L"MelvorBase:"+str(animal,L"Id")) || survey==survey_times.end() ||
            !requirements_met(animal,save)) continue;
        auto tool=animal.GetNamedValue(L"Tool");
        if (tool.ValueType()!=JsonValueType::Null && !tools.contains(std::wstring(tool.GetString()))) continue;
        auto [first,last]=traps.equal_range(str(animal,L"TrapType"));
        if (first==last) continue;
        try {
            for (auto it=first; it!=last; ++it) {
                const auto& trap=it->second;
                JsonObject trap_modifiers{nullptr};
                if (trap.bonuses && trap.bonuses.ValueType()==JsonValueType::Array) {
                    trap_modifiers=JsonObject();
                    trap_modifiers.SetNamedValue(L"Component",trap.bonuses);
                }
                auto evaluate=[&](const ActiveBonuses& bonuses) -> std::optional<RatedCycle> {
                    auto active=bonuses;
                    if (trap_modifiers) active.push_back({trap_modifiers,1,{}});
                    const auto stat=target_bonuses(active,animal,entity,L"MelvorBase:HuntingAction");
                    const double found_base=animal.GetNamedNumber(L"BaseTrackSuccessChance");
                    const double caught_base=animal.GetNamedNumber(L"BaseTrapSuccessChance");
                    const double found=probability(found_base*(1+stat(L"IncreasedTrackingSuccessChance"))+stat(L"FlatTrackingSuccessChance"));
                    const double caught=probability(caught_base*(1+stat(L"IncreasedTrappingSuccessChance"))+stat(L"FlatTrappingSuccessChance"));
                    if (caught<=0) return std::nullopt;
                    const double miss=1-found;
                    auto range=[&](const wchar_t* lo,const wchar_t* hi,std::wstring_view kind) {
                        const std::wstring name(kind);
                        const double flat=stat(L"Flat"+name+L"Interval"), pct=stat(L"Percent"+name+L"Interval");
                        const double low=timed_ms(animal.GetNamedNumber(lo)+flat+stat(L"FlatMin"+name+L"Interval"),
                                                   0,pct+stat(L"PercentMin"+name+L"Interval"));
                        const double high=timed_ms(animal.GetNamedNumber(hi)+flat+stat(L"FlatMax"+name+L"Interval"),
                                                    0,pct+stat(L"PercentMax"+name+L"Interval"));
                        return (low+std::max(low,high))/2;
                    };
                    const double track=range(L"BaseMinTrackInterval",L"BaseMaxTrackInterval",L"Tracking");
                    const double flat_steps=stat(L"FlatTrackingSteps");
                    const int min_steps=static_cast<int>(std::max(1.0,animal.GetNamedNumber(L"BaseMinTrackingSteps")+flat_steps+stat(L"FlatMinTrackingSteps")));
                    const int max_steps=static_cast<int>(std::max(static_cast<double>(min_steps),animal.GetNamedNumber(L"BaseMaxTrackingSteps")+flat_steps+stat(L"FlatMaxTrackingSteps")));
                    const double skip=probability(stat(L"SkipTrackingStepChance"));
                    double first_steps=0;
                    for (int steps=min_steps; steps<=max_steps; ++steps) first_steps+=expected_steps(steps,skip);
                    first_steps/=max_steps-min_steps+1;
                    const double retry_track=(1-probability(stat(L"TrappingReattemptChance")))*expected_steps(min_steps,skip)*track;
                    const double initial=(1+miss+miss*miss)*timed_ms(survey->second,stat(L"FlatSurveyInterval"),stat(L"PercentSurveyInterval"))+first_steps*track;
                    const double trapping=range(L"BaseMinTrapInterval",L"BaseMaxTrapInterval",L"Trapping");
                    const double ms=trapping+caught*initial+(1-caught)*retry_track;
                    const double double_chance=probability(stat(L"DoublingChance"));
                    MoneyBreakdown value;
                    for (auto entry : animal.GetNamedArray(L"Products")) {
                        auto product=entry.GetObject();
                        const double qty=std::max(1.0,std::floor((product.GetNamedNumber(L"Quantity")+stat(L"FlatProductQuantity"))*(1+stat(L"PercentProductQuantity"))));
                        value.items+=caught*prices.at(str(product,L"Item"))*product.GetNamedNumber(L"Chance")*
                            ((1-double_chance)*mean_hunting_quantity(qty,1)+double_chance*mean_hunting_quantity(qty,2));
                    }
                    for (auto entry : animal.GetNamedArray(L"SurveyingProducts")) {
                        auto product=entry.GetObject();
                        const double none=1-product.GetNamedNumber(L"Chance");
                        value.byproducts+=caught*(1+double_chance)*product_value(product,prices,1-found*none-miss*found*none*none-miss*miss*none*none*none);
                    }
                    const double consumed=1-probability(stat(L"PreservationChance"));
                    value.supplies=trap.price*consumed;
                    const double net=value.net();
                    std::optional<long long> attempts;
                    if (consumed>0) attempts=static_cast<long long>(std::min(1e15,std::floor(trap.stock/consumed)));
                    return RatedCycle{{str(animal,L"DisplayName"),L"Hunting",3600000*net/ms,attempts,net,ms/1000,
                                       L"with "+trap.name,(initial+trapping-ms)/1000,value},
                                      {{L"MelvorBase:GainExperience",caught}}};
                };
                auto base=evaluate(skill_active);
                if (base && base->method.gp_per_hour>0) {
                    add_boost_estimates(*base,boosts,animal,entity,evaluate);
                    methods.push_back(std::move(base->method));
                }
            }
        } catch (const std::out_of_range&) {}
    }
}

std::wstring_view sightings_log(const std::wstring& recipe) {
    if (recipe==L"FallenStar") return L"MelvorBase:StarfallSightingsLog";
    if (recipe==L"GoldenFallenStar") return L"MelvorBase:GoldenStarfallSightingsLog";
    if (recipe==L"MeteoriteOre") return L"MelvorBase:MeteoriteSightingsLog";
    return {};
}

// A rock breaks on a successful roll or after max_hits consecutive misses.
// The chance of a forced break at hit t is (1-chance)^max_hits times the
// probability of a break max_hits earlier, with a fresh rock at hit zero.
double breaks_per_hit(long long hits,double chance,double max_hits) {
    if (max_hits==1) return 1;
    double expected=hits*chance;
    const double forced=std::pow(1-chance,max_hits);
    for (double at=max_hits, weight=forced; at<=hits && weight>1e-14; at+=max_hits, weight*=forced)
        expected+=weight*(1+(hits-at)*chance);
    return expected/hits;
}

// Items some recipe or gathering action produces, so a supply of them can be made again.
// An ingredient nothing produces (a unique damaged tool, say) is a one-off.
void collect_products(const IJsonValue& value,const std::set<std::wstring>& items,std::set<std::wstring>& produced) {
    switch (value.ValueType()) {
    case JsonValueType::String:
        if (const std::wstring id(value.GetString()); items.contains(id)) produced.insert(id);
        break;
    case JsonValueType::Array:
        for (const auto& element : value.GetArray()) collect_products(element,items,produced);
        break;
    case JsonValueType::Object:
        for (const auto& entry : value.GetObject()) {
            const auto key=entry.Key();
            if (key!=L"Ingredients" && key!=L"Requirements" && key!=L"DisplayRequirements" && key!=L"AccessRequirements")
                collect_products(entry.Value(),items,produced);
        }
        break;
    default: break;
    }
}

std::set<std::wstring> producible_items(const JsonObject& objects) {
    std::set<std::wstring> items, produced;
    for (auto value : objects.GetNamedArray(L"Item")) items.insert(L"MelvorBase:"+str(value.GetObject(),L"Id"));
    for (const auto kind : {L"ArtisanRecipe",L"CookingRecipe",L"FiremakingRecipe",L"MiningRecipe",L"WoodcuttingRecipe",
                            L"FishingRecipe",L"FarmingRecipe",L"HuntingAnimal",L"ThievingRecipe",L"RanchingAnimal",
                            L"GrainMillRecipe",L"HerbloreRecipe"}) {
        if (!objects.HasKey(kind)) continue;
        for (const auto& recipe : objects.GetNamedArray(kind)) collect_products(recipe,items,produced);
    }
    return produced;
}

// A guild rank is reached once the character has earned its share of the skill's guild points.
// Each task is worth the points of its category, and the shares come from the game's rank table.
void reach_guild_ranks(const JsonObject& objects,const JsonObject& configs,ProgressSnapshot& save) {
    if (!save.guild_read) return;
    std::map<std::wstring,double> category_points, task_points, rank_share;
    for (auto value : objects.GetNamedArray(L"MasteryGuildCategory")) {
        auto category=value.GetObject();
        category_points[L"MelvorBase:"+str(category,L"Id")]=category.GetNamedNumber(L"BasePoints");
    }
    for (auto value : objects.GetNamedArray(L"MasteryGuildTask")) {
        auto task=value.GetObject();
        const auto category=category_points.find(str(task,L"Category"));
        if (category!=category_points.end()) task_points[L"MelvorBase:"+str(task,L"Id")]=category->second;
    }
    for (auto value : objects.GetNamedArray(L"MasteryGuildRank")) {
        auto rank=value.GetObject();
        rank_share[L"MelvorBase:"+str(rank,L"Id")]=rank.GetNamedNumber(L"PointPercentRequired");
    }
    for (const auto& entry : configs) {
        const std::wstring skill(entry.Key());
        const auto done=save.guild_tasks_done.find(skill);
        if (done==save.guild_tasks_done.end() || entry.Value().ValueType()!=JsonValueType::Object) continue;
        try {
            const auto config=entry.Value().GetObject();
            const auto tasks=configured_ids(config,L"MasteryGuildTasks");
            double total=0, earned=0;
            for (const auto& id : tasks) {
                const auto points=task_points.find(id);
                if (points!=task_points.end()) total+=points->second;
            }
            for (const auto& id : done->second) {
                const auto points=task_points.find(id);
                if (tasks.contains(id) && points!=task_points.end()) earned+=points->second;
            }
            if (total<=0) continue;
            for (const auto& id : configured_ids(config,L"MasteryGuildRanks")) {
                const auto share=rank_share.find(id);
                if (share!=rank_share.end() && earned>=share->second*total-1e-9) save.guild_ranks.insert(id);
            }
        } catch (const winrt::hresult_error&) {
            // A skill without readable guild data simply earns no guild bonuses.
        }
    }
}

MoneyRanking calculate(const JsonObject& root,const ProgressSnapshot& saved) {
    auto objects=root.GetNamedObject(L"Objects");
    auto configs=root.GetNamedObject(L"EntityConfig");
    ProgressSnapshot save=saved;
    reach_guild_ranks(objects,configs,save);
    const auto producible=producible_items(objects);
    MoneyRanking result{save.activity.character};
    Prices prices;
    for (auto value : objects.GetNamedArray(L"Item")) {
        auto item=value.GetObject();
        auto sale=item.GetNamedValue(L"SellsFor");
        if (sale.ValueType()!=JsonValueType::Object) continue;
        auto price=sale.GetObject();
        if (str(price,L"Currency")==L"MelvorBase:GoldPieces")
            prices.emplace(L"MelvorBase:"+str(item,L"Id"),price.GetNamedNumber(L"Quantity"));
    }
    for (std::wstring skill : {L"Fishing",L"Cooking",L"Firemaking",L"Mining",L"Woodcutting",L"Smithing",L"Crafting",L"Fletching",L"Runecrafting"}) {
        if (!save.skills.contains(skill)) continue;
        const bool trees=skill==L"Woodcutting";
        const bool mining=skill==L"Mining";
        const bool fishing=skill==L"Fishing", cooking=skill==L"Cooking", burning=skill==L"Firemaking";
        std::wstring recipe_type=L"ArtisanRecipe", category_type=L"RecipeCategory";
        if (trees || mining || fishing || cooking || burning) recipe_type=skill+L"Recipe";
        if (trees || mining) category_type=skill+L"RecipeCategory";
        if (fishing) category_type=L"FishingLocation";
        auto& methods=(fishing || mining || trees) ? result.gathering : result.crafting;
        const auto entity=L"MelvorBase:"+skill;
        const auto stats_type=L"MelvorBase:"+(recipe_type==L"ArtisanRecipe" ? std::wstring(L"Artisan") : skill)+L"Action";
        auto config=configs.GetNamedObject(entity);
        auto active=skill_bonuses(objects,config,save,entity);
        std::wstring bait_name;
        long long bait_stock=0;
        double bait_price=0;
        if (fishing && save.bank_read && !save.selected_fishing_bait.empty()) {
            const auto stock=save.bank_ids.find(save.selected_fishing_bait);
            const auto price=prices.find(save.selected_fishing_bait);
            if (stock!=save.bank_ids.end() && stock->second>0 && price!=prices.end()) {
                for (const auto& entry : objects.GetNamedArray(L"Item")) {
                    const auto item=entry.GetObject();
                    if (L"MelvorBase:"+str(item,L"Id")!=save.selected_fishing_bait) continue;
                    const auto caps=item.GetNamedObject(L"Capabilities");
                    if (caps.HasKey(L"MelvorBase:FishingBait")) {
                        const auto bait=caps.GetNamedObject(L"MelvorBase:FishingBait");
                        active.push_back({bait.GetNamedObject(L"Bonuses"),1,{}});
                        bait_name=str(item.GetNamedObject(L"DisplayName"),L"Singular");
                        bait_stock=stock->second;
                        bait_price=price->second;
                    }
                    break;
                }
            }
        }
        const auto boosts=owned_boosts(objects,config,save,entity,prices,active);
        std::set<std::wstring> recipes, categories;
        for (auto value : config.GetNamedArray(L"Recipes"))
            recipes.insert(str(value.GetObject(),L"Id"));
        for (auto value : objects.GetNamedArray(category_type)) {
            auto category=value.GetObject();
            if (requirements_met(category,save)) categories.insert(L"MelvorBase:"+str(category,L"Id"));
        }
        for (auto definition : objects.GetNamedArray(recipe_type)) {
            auto r=definition.GetObject();
            const auto category=str(r,fishing ? L"Location" : L"Category");
            const auto log=mining ? sightings_log(str(r,L"Id")) : std::wstring_view{};
            long long logs=0;
            if (!log.empty()) {
                const std::wstring id(log);
                logs=owned_toolbelt_item(save,entity,id);
                if (logs<=0) continue;
            }
            if (!recipes.contains(L"MelvorBase:"+str(r,L"Id")) || !categories.contains(category) ||
                category==L"MelvorBase:Quests" || !requirements_met(r,save,log)) continue;
            try {
                bool renewable=true;
                auto evaluate=[&](const ActiveBonuses& bonuses) -> std::optional<RatedCycle> {
                    const auto stat=target_bonuses(bonuses,r,entity,stats_type);
                    const double doubled=1+probability(stat(L"DoublingChance"));
                    auto item_stats=[&](const JsonObject& product) {
                        return target_bonuses(bonuses,r,entity,stats_type,str(product,L"Item"));
                    };
                    auto extra_products=[&](const wchar_t* field,const wchar_t* flat,const wchar_t* percent,const wchar_t* qty) {
                        double value=0;
                        for (auto drop : r.GetNamedArray(field)) {
                            auto product=drop.GetObject();
                            const auto bonus=item_stats(product);
                            const double chance=probability((product.GetNamedNumber(L"Chance")+bonus(flat))*(1+bonus(percent)));
                            value+=prices.at(str(product,L"Item"))*chance*
                                std::max(0.0,product.GetNamedNumber(L"Quantity")+std::trunc(bonus(qty)));
                        }
                        return value;
                    };
                    double steps=1;
                    int recipe_steps=0;
                    EventRates events;
                    MoneyBreakdown value;
                    double interval{};
                    if (fishing) {
                        const double lo=timed_ms(r.GetNamedNumber(L"BaseMinInterval"),stat(L"FlatMinInterval"),stat(L"PercentMinInterval"));
                        const double hi=timed_ms(r.GetNamedNumber(L"BaseMaxInterval"),stat(L"FlatMaxInterval"),stat(L"PercentMaxInterval"));
                        interval=(lo+std::max(lo,hi))/2;
                    } else interval=timed_ms(r.GetNamedNumber(L"BaseInterval"),stat(L"FlatInterval"),stat(L"PercentInterval"));
                    std::optional<long long> batches;
                    std::optional<FishingBaitEstimate> bait;
                    std::wstring detail;
                    if (fishing) {
                        value=fishing_value(r,prices,stat);
                        events[L"MelvorBase:FishingFishRecipe"]=1;
                        if (bait_stock>0) {
                            const auto bait_stats=target_bonuses(bonuses,r,entity,L"MelvorBase:FishingBait");
                            const double used=1-probability(bait_stats(L"PreservationChance"));
                            value.supplies+=used*bait_price;
                            if (used>0) batches=static_cast<long long>(std::min(1e15,std::floor(bait_stock/used)));
                            bait=FishingBaitEstimate{bait_name,used*3600000/interval,bait_stock};
                            renewable=producible.contains(save.selected_fishing_bait);
                        }
                    } else if (mining) {
                        const double chance=probability(r.GetNamedNumber(L"BaseProductChance")*(1+stat(L"PercentIncreaseRockBreakChance")));
                        if (!(chance>0 && chance<=1)) return std::nullopt;
                        // Each failed hit advances prospecting; the last hit is guaranteed.
                        const double max_hits=std::max(1.0,std::ceil((0.9999-stat(L"FlatMinimumProspecting"))/chance));
                        steps=(1-std::pow(1-chance,max_hits))/chance;
                        auto product=r.GetNamedObject(L"Product");
                        // A sightings log is used on every hit, whether the rock breaks or not.
                        const double hits_per_cycle=log.empty() ? steps : 1;
                        const double breaks_per_cycle=log.empty() ? 1 : breaks_per_hit(logs,chance,max_hits);
                        value.items=breaks_per_cycle*prices.at(str(product,L"Item"))*
                            (product.GetNamedNumber(L"Quantity")+stat(L"FlatProductQuantity")+probability(stat(L"AdditionalProductQuantityChance")))*
                            (1+2*probability(stat(L"ShatterChance")));
                        value.byproducts+=hits_per_cycle*extra_products(L"RandomProductsPerHit",L"FlatOnHitItemChance",L"PercentOnHitItemChance",L"FlatOnHitItemQuantity");
                        for (auto [field,bonus,per_hit] : {std::tuple{L"BarItem",L"BarItemChance",false},
                                                          {L"StoneItem",L"StoneItemChance",true},
                                                          {L"EssenceItem",L"EssenceItemChance",true}}) {
                            auto item=r.GetNamedValue(field);
                            if (item.ValueType()==JsonValueType::String && stat(bonus)>0)
                                value.byproducts+=prices.at(std::wstring(item.GetString()))*probability(stat(bonus))*(per_hit ? hits_per_cycle : breaks_per_cycle);
                        }
                        value.items*=doubled;
                        value.byproducts*=doubled;
                        events[L"MelvorBase:MiningMineRock"]=hits_per_cycle;
                        if (!log.empty()) {
                            steps=1;
                            batches=logs;
                            value.supplies=prices.at(std::wstring(log));
                            renewable=producible.contains(std::wstring(log));
                            detail=logs==1 ? L"sightings log" : L"sightings logs";
                        }
                    } else if (trees) {
                        const double health=(r.GetNamedNumber(L"BaseMaxHealth")+stat(L"FlatMaxHealth"))*(1+stat(L"PercentMaxHealth"));
                        steps=tree_hits(static_cast<int>(std::clamp(std::ceil(health),1.0,10000.0)),stat);
                        auto product=r.GetNamedObject(L"Product");
                        value.items=prices.at(str(product,L"Item"))*(product.GetNamedNumber(L"Quantity")+std::trunc(item_stats(product)(L"FlatProductQuantity")));
                        value.byproducts+=steps*extra_products(L"RandomProductsPerHit",L"FlatOnHitItemChance",L"PercentOnHitItemChance",L"FlatOnHitItemQuantity")
                            +extra_products(L"RandomProductsPerCut",L"FlatOnCutItemChance",L"PercentOnCutItemChance",L"FlatOnCutItemQuantity");
                        value.items*=doubled;
                        value.byproducts*=doubled;
                        events[L"MelvorBase:WoodcuttingDamageTree"]=steps;
                        events[L"MelvorBase:WoodcuttingCutTree"]=1;
                    } else {
                        auto costs=r.GetNamedObject(L"Ingredients");
                        if (!save.bank_read || costs.GetNamedArray(L"Currencies").Size()) return std::nullopt;
                        std::map<std::wstring,long long> needed;
                        for (auto input : costs.GetNamedArray(L"Items")) {
                            auto item=input.GetObject();
                            needed[str(item,L"Item")]+=static_cast<long long>(item.GetNamedNumber(L"Quantity"));
                        }
                        if (needed.empty()) return std::nullopt;
                        for (const auto& [id,qty] : needed) renewable&=producible.contains(id);
                        const auto products=r.GetNamedArray(L"Products");
                        if (cooking && products.Size()!=1) return std::nullopt;
                        double success=1;
                        if (cooking) {
                            const double proficiency=std::max(0.0,save.skills.at(skill).level+stat(L"FlatProficiency"));
                            const double difficulty=std::max(0.0,r.GetNamedNumber(L"Difficulty")+stat(L"FlatDifficulty"));
                            success=probability((69+proficiency)/(69+difficulty));
                        }
                        for (auto entry : products) {
                            auto product=entry.GetObject();
                            const auto bonus=item_stats(product);
                            const double chance=product.GetNamedNumber(L"Chance");
                            const double adjusted_chance=burning ?
                                probability(chance*(1+bonus(L"IncreasedProductChance"))+bonus(L"FlatProductChance")) : chance;
                            const double quantity=std::max(1.0,std::floor((product.GetNamedNumber(L"Quantity")+bonus(L"FlatProductQuantity"))*
                                (1+bonus(L"PercentProductQuantity"))));
                            value.items+=prices.at(str(product,L"Item"))*quantity*adjusted_chance*success*doubled;
                        }
                        if (burning) {
                            auto reward=r.GetNamedValue(L"CurrencyReward");
                            if (reward.ValueType()==JsonValueType::Object && str(reward.GetObject(),L"Currency")==L"MelvorBase:GoldPieces")
                                value.raw_gp+=std::max(1.0,std::floor(reward.GetObject().GetNamedNumber(L"Quantity")*(1+stat(L"PercentCurrencyReward"))))*doubled;
                        }
                        const double consumed=(1-probability(stat(L"PreservationChance")))*
                            (1-(1-success)*probability(stat(L"PreservationChanceOnFail")));
                        long long guaranteed=std::numeric_limits<long long>::max();
                        for (const auto& [id,base_qty] : needed) {
                            if (base_qty<=0) { guaranteed=0; break; }
                            const auto qty=static_cast<long long>(std::max(1.0,std::floor(base_qty*(1+stat(L"PercentIngredientCost")))));
                            auto owned=save.bank_ids.find(id);
                            guaranteed=std::min(guaranteed,owned==save.bank_ids.end()?0LL:owned->second/qty);
                            value.supplies+=qty*consumed*prices.at(id);
                        }
                        if (!guaranteed) return std::nullopt;
                        if (consumed>0) batches=static_cast<long long>(std::min(1e15,std::floor(guaranteed/consumed)));
                        if (cooking) {
                            events[L"MelvorBase:CookRecipe"]=1;
                            events[L"MelvorBase:GainExperience"]=success;
                            events[L"MelvorBase:ActionGainItem"]=success*products.GetAt(0).GetObject().GetNamedNumber(L"Chance");
                        } else if (burning) {
                            events[L"MelvorBase:FiremakingBurnRecipe"]=1;
                        } else {
                            recipe_steps=static_cast<int>(std::max(1.0,r.GetNamedNumber(L"Steps")+std::trunc(stat(L"FlatSteps"))));
                            steps=expected_steps(recipe_steps,probability(stat(L"SkipStepChance")));
                            events[L"MelvorBase:ArtisanPerformStep"]=steps;
                            events[L"MelvorBase:ArtisanCreateRecipe"]=1;
                            events[L"MelvorBase:GainExperience"]=1;
                        }
                    }
                    const double ms=steps*interval, net=value.net();
                    if (ms<=0) return std::nullopt;
                    return RatedCycle{{str(r,L"DisplayName"),skill,3600000.0*net/ms,batches,net,ms/1000,std::move(detail),0,value,{},std::move(bait)},
                                      std::move(events),recipe_steps};
                };
                auto base=evaluate(active);
                if (base && base->method.gp_per_hour>0) {
                    base->method.renewable=renewable;
                    add_boost_estimates(*base,boosts,r,entity,evaluate);
                    methods.push_back(std::move(base->method));
                }
            } catch (const std::out_of_range&) { /* An unknown sale price cannot be valued. */ }
        }
    }
    if (save.skills.contains(L"Thieving"))
        add_thieving(objects,configs.GetNamedObject(L"MelvorBase:Thieving"),save,prices,result.gathering);
    if (save.skills.contains(L"Hunting"))
        add_hunting(objects,configs.GetNamedObject(L"MelvorBase:Hunting"),save,prices,result.gathering);
    // A one-off method (a supply nothing in the game produces) whose stock runs out within the hour
    // cannot sustain its hourly rate: rank it by the GP it can really earn, its total net GP.
    // Methods whose supplies can be made again keep their hourly rate. Rows show both numbers.
    auto first_hour=[](const MoneyMethod& m) {
        return m.one_off() ? *m.batches*m.net_per_batch : m.gp_per_hour;
    };
    for (auto* methods : {&result.crafting, &result.gathering}) {
        std::sort(methods->begin(),methods->end(),[&](const auto& a,const auto& b) {
            if (first_hour(a)!=first_hour(b)) return first_hour(a)>first_hour(b);
            if (a.gp_per_hour!=b.gp_per_hour) return a.gp_per_hour>b.gp_per_hour;
            return std::tie(a.skill,a.name)<std::tie(b.skill,b.name);
        });
        if (methods->size()>20) methods->resize(20);
    }
    return result;
}
}
MoneyRanking rank_money_methods(const std::filesystem::path& game, const ProgressSnapshot& save) {
    if (!save.ranking_supported) throw std::runtime_error("GP rankings require a supported full-game save");
    try {
        return calculate(read_game_catalog(game),save);
    } catch (const winrt::hresult_error&) {
        throw std::runtime_error("Could not read the installed game's recipe data");
    }
}
}
