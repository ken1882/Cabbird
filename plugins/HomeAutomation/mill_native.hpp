#pragma once

// Stone mill (製粉所) production through the game's own home requests.
// Recipes come from the mill's production list (ProductConfigData, multi-quality "food" recipes only,
// so the salt made from ore is left out). TDProductsMultiQuality.calculateNeedMaterial names one
// material group and the amount per unit; TDFoodMaterialGroup.includeItems maps each crop of the group
// to its quality, and a crop makes the product of the same quality. An order is
// ReqCook(building, recipe, units, {crop}, {per unit}); finished output is ReqProductFinish.
#include "cabbird/plugin_support/native_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace cabbird::plugins::mill {
using native::Object;
using native::Runtime;
using Clock = std::chrono::steady_clock;

// Game configuration supplied by the package Profile.
struct Layout {
    std::int32_t millGroup{}, itemTypeLow{}, itemTypeHigh{};
};

struct Crop {
    int crop{}, quality{}, have{}, out{}, product{};
    std::string cropName, outName;
};
struct Recipe {
    int id{}, per{};
    bool locked{};
    std::string name;
    std::vector<Crop> crops;
};
struct Item {
    int id{}, count{}, type{};
    std::string name;
};
struct Mill {
    std::uint32_t guid{};
    int queued{}, max{}, left{}, done{};
    bool ready{};
};
struct Job {
    int crop{}, units{};  // units -1: as many as the stock allows
};
enum class Outcome { Sent, Wait, Full, Idle, NoMill };
struct TickResult {
    Outcome outcome{};
    int collected{}, confirmedCrop{}, confirmedUnits{}, refusedCrop{}, sentCrop{}, sentUnits{};
    int sleepSeconds{};  // Full / Idle: until the earliest mill finishes its whole queue
};

constexpr auto World = "Lens.Gameplay.Modules.Azur.AzurWorld";
constexpr auto HomeStore = "Lens.Gameplay.UI.Home.HomeStore";
constexpr auto ProductModule = "Lens.Gameplay.UI.Home.HomeStoreModule_Product";
constexpr auto BuildData = "Lens.Gameplay.UI.Home.HomeBuildData";
constexpr auto Table = "Azur.Gameplay.Table.";

inline Object* Call(Runtime& r, Object* object, const char* method, const char* result,
                    std::initializer_list<std::string_view> parameters = {}, std::initializer_list<void*> args = {}) {
    native::Require(object != nullptr, std::string(method) + " receiver is unavailable");
    return r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(object), method, result, parameters), object, args);
}
inline int Int(Runtime& r, Object* object, const char* getter) {
    return object ? r.Value<std::int32_t>(Call(r, object, getter, "System.Int32")) : 0;
}
inline std::string Text(Runtime& r, Object* value) {
    return value ? r.View().ReadString(value).value_or(std::string{}) : std::string{};
}
// A table row is a struct; rowOffset 0 is the empty row GetData returns for an unknown id.
inline Object* Row(Runtime& r, const std::string& table, std::int32_t id) {
    if (id <= 0) return nullptr;
    bool errors{};
    auto* row = r.Invoke(r.Method(Table + table + "Table", "GetData", Table + table, {"System.Int32", "System.Boolean"}, true),
        nullptr, {&id, &errors});
    return row && r.Read<std::int32_t>(row, "rowOffset", "System.Int32") > 0 ? row : nullptr;
}
inline std::vector<std::vector<std::int32_t>> Pairs(Runtime& r, Object* row, const char* getter) {
    std::vector<std::vector<std::int32_t>> result;
    for (auto* inner : r.Items(Call(r, row, getter,
             "System.Collections.Generic.List<System.Collections.Generic.List<System.Int32>>"), 256))
        result.push_back(r.Ints(inner, 16));
    return result;
}
inline std::string ItemName(Runtime& r, int id) {
    auto* row = Row(r, "TDCommonItem", id);
    auto* name = row ? Call(r, row, "get_name", "Lens.Gameplay.Modules.BigWorld.Config.LangString") : nullptr;
    return name ? Text(r, Call(r, name, "get_value", "System.String")) : std::string{};
}
inline Object* Store(Runtime& r) {
    auto* store = r.Invoke(r.Method(HomeStore, "GetStore", HomeStore, {}, true));
    native::Require(store != nullptr, "Home store is not active");
    return store;
}
inline Object* Products(Runtime& r, Object* store) {
    auto* module = Call(r, store, "get_ProductModule", ProductModule);
    native::Require(module != nullptr, "Home production module is not active");
    return module;
}
inline Object* Bag(Runtime& r) {
    auto* bag = r.Invoke(r.Method(World, "get_BagMgr", "Azur.Gameplay.PlayerModule.BagManager", {}, true));
    native::Require(bag != nullptr, "Inventory is not active");
    return bag;
}
inline int Have(Runtime& r, Object* bag, std::int32_t id) {
    return r.Value<std::int32_t>(Call(r, bag, "getItemNumByItemId", "System.Int32", {"System.Int32"}, {&id}));
}
inline double ServerNow(Runtime& r) {
    return r.Value<double>(r.Invoke(r.Method("Azur.Gameplay.Core.Misc.TimeUtility", "get_NowServer", "System.Double", {}, true)));
}

struct Building {
    Object* data{};
    std::uint32_t guid{};
    std::int32_t id{};
};

inline std::vector<Building> FindProductionBuildings(Runtime& r, Object* store,
                                                      std::initializer_list<std::int32_t> groups) {
    std::vector<Building> result;
    auto* builds = Call(r, store, "GetBuildDatas",
        "System.Collections.Generic.Dictionary<System.UInt32,Lens.Gameplay.UI.Home.HomeBuildData>");
    for (auto* build : r.Items(builds, 4096)) {
        if (!build) continue;
        const auto id = static_cast<std::int32_t>(r.Read<std::uint32_t>(build, "buildId", "System.UInt32"));
        const auto group = Int(r, Row(r, "TDHomeBuildingProduction", id), "get_groupId");
        if (std::find(groups.begin(), groups.end(), group) == groups.end()) continue;
        result.push_back({build, r.Read<std::uint32_t>(build, "guid", "System.UInt32"), id});
    }
    std::sort(result.begin(), result.end(), [](const Building& a, const Building& b) { return a.guid < b.guid; });
    return result;
}

struct Queue {
    int count{}, left{}, done{};
    double seconds{};  // until the whole queue is done; 0 when nothing is timed yet
};

inline std::vector<Object*> QueueItems(Runtime& r, Object* build) {
    return r.Items(r.Read<Object*>(build, "products",
        "System.Collections.Generic.List<Lens.Gameplay.UI.Home.HomeBuildProductData>"), 256);
}

inline int MaxQueue(Runtime& r, Object* module, std::int32_t building) {
    return r.Value<std::int32_t>(Call(r, module, "GetMaxproduceQueueNum", "System.Int32", {"System.Int32"}, {&building}));
}

// Only the running order carries times (startTime..finishTime for the current unit, totalFinishTime for
// the order); the orders behind it are estimated with the current unit's duration.
inline Queue Progress(Runtime& r, Object* build, double now) {
    Queue q;
    double finish{}, unit{};
    int waiting{};
    for (auto* product : QueueItems(r, build)) {
        ++q.count;
        const auto total = static_cast<int>(r.Read<std::uint32_t>(product, "totalCount", "System.UInt32"));
        q.left += total;
        q.done += static_cast<int>(r.Read<std::uint32_t>(product, "finishCount", "System.UInt32"));
        const double end = r.Read<std::uint32_t>(product, "totalFinishTime", "System.UInt32");
        if (total > 0 && end > 0) {
            finish = std::max(finish, end);
            unit = std::max(unit, static_cast<double>(r.Read<std::uint32_t>(product, "finishTime", "System.UInt32")) -
                r.Read<std::uint32_t>(product, "startTime", "System.UInt32"));
        } else if (total > 0) {
            waiting += total;
        }
    }
    if (finish > 0) q.seconds = std::max(0.0, finish - now) + waiting * std::max(unit, 0.0);
    return q;
}

class State {
public:
    void Reset() { failed_.clear(); pending_.reset(); byCrop_.clear(); }
    // Crops whose order the mill refused in this run.
    [[nodiscard]] bool Refused() const noexcept { return !failed_.empty(); }

    std::vector<Building> Mills(Runtime& r, const Layout& layout) {
        return FindProductionBuildings(r, Store(r), {layout.millGroup});
    }

    std::vector<Recipe> Recipes(Runtime& r, const Layout& layout) {
        std::vector<Recipe> list;
        byCrop_.clear();
        const auto mills = Mills(r, layout);
        if (mills.empty()) return list;
        auto* module = Products(r, Store(r));
        auto* bag = Bag(r);
        std::int32_t building = mills.front().id, page = -1;
        auto* configs = Call(r, module, "GetProductDataListForPageProduct",
            "System.Collections.Generic.List<Lens.Gameplay.UI.Home.ProductConfigData>",
            {"System.Int32", "System.Int32"}, {&building, &page});
        for (auto* config : r.Items(configs, 1024)) {
            if (!config || !r.Read<bool>(config, "IsFood", "System.Boolean")) continue;
            Recipe recipe;
            recipe.id = r.Read<std::int32_t>(config, "Id", "System.Int32");
            recipe.locked = r.Read<bool>(config, "IsLock", "System.Boolean");
            recipe.name = Text(r, r.Read<Object*>(config, "ItemName", "System.String"));
            auto* row = Row(r, "TDProductsMultiQuality", recipe.id);
            if (!row) continue;
            const auto need = Pairs(r, row, "get_calculateNeedMaterial");
            // One crop group and nothing else: recipes with extra fixed materials are not crop flours.
            if (need.size() != 1 || need[0].size() < 2 || !Pairs(r, row, "get_uncalculateNeedMaterial").empty()) continue;
            recipe.per = need[0][1];
            std::map<int, int> productByQuality;
            for (const auto& output : Pairs(r, row, "get_productId"))
                if (output.size() >= 2) productByQuality[output[0]] = output[1];
            auto* group = Row(r, "TDFoodMaterialGroup", need[0][0]);
            auto* items = group ? Call(r, group, "get_includeItems",
                "System.Collections.Generic.Dictionary<System.Int32,System.Int32>") : nullptr;
            for (auto crop : r.Ints(items ? r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(items), "get_Keys", "@ref"), items) : nullptr, 256)) {
                const auto quality = r.Value<std::int32_t>(Call(r, items, "get_Item", "System.Int32", {"System.Int32"}, {&crop}));
                const auto product = productByQuality.find(quality);
                if (product == productByQuality.end()) continue;
                const auto out = Reward(r, product->second);
                recipe.crops.push_back({crop, quality, Have(r, bag, crop), out, product->second, ItemName(r, crop), ItemName(r, out)});
            }
            if (recipe.crops.empty()) continue;
            std::sort(recipe.crops.begin(), recipe.crops.end(), [](const Crop& a, const Crop& b) { return a.quality < b.quality; });
            for (const auto& crop : recipe.crops) byCrop_[crop.crop] = {recipe.id, recipe.per, crop.product, recipe.locked};
            list.push_back(std::move(recipe));
        }
        return list;
    }

    std::vector<Mill> Status(Runtime& r, const Layout& layout) {
        std::vector<Mill> result;
        const auto mills = Mills(r, layout);
        if (mills.empty()) return result;
        auto* module = Products(r, Store(r));
        const auto now = ServerNow(r);
        for (const auto& mill : mills) {
            const auto queue = Progress(r, mill.data, now);
            result.push_back({mill.guid, queue.count, MaxQueue(r, module, mill.id), queue.left, queue.done, CanReward(r, mill.data)});
        }
        return result;
    }

    std::vector<Item> Items(Runtime& r, const Layout& layout) {
        std::vector<Item> result;
        auto* dictionary = r.Read<Object*>(Bag(r), "itemDic",
            "System.Collections.Generic.Dictionary<System.Int32,Azur.Gameplay.PlayerModule.BagManager.BagItemData>");
        if (!dictionary) return result;
        for (auto id : r.Ints(r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(dictionary), "get_Keys", "@ref"), dictionary), 100000)) {
            const auto type = Int(r, Row(r, "TDCommonItem", id), "get_type");
            if (type < layout.itemTypeLow || type > layout.itemTypeHigh) continue;
            auto* item = Call(r, dictionary, "get_Item", "Azur.Gameplay.PlayerModule.BagManager.BagItemData", {"System.Int32"}, {&id});
            const auto count = item ? r.Read<std::int32_t>(item, "itemNum", "System.Int32") : 0;
            if (count > 0) result.push_back({id, count, type, ItemName(r, id)});
        }
        return result;
    }

    // jobs are handled in order. confirmWait: seconds an order may take before it counts as refused.
    TickResult Tick(Runtime& r, const Layout& layout, const std::vector<Job>& jobs, int reserve, bool collect,
                    double confirmWait) {
        TickResult result;
        if (byCrop_.empty()) Recipes(r, layout);
        const auto mills = Mills(r, layout);
        if (mills.empty()) { result.outcome = Outcome::NoMill; return result; }
        auto* module = Products(r, Store(r));
        auto* bag = Bag(r);
        const auto now = ServerNow(r);
        if (collect) result.collected = Collect(r, module, mills, now);
        if (pending_) {
            // A smaller stock or a longer queue both mean the server took the order (a harvest may add crops).
            int queued = -1;
            for (const auto& mill : mills)
                if (mill.guid == pending_->guid) queued = static_cast<int>(QueueItems(r, mill.data).size());
            if (Have(r, bag, pending_->crop) < pending_->before || queued > pending_->queued) {
                result.confirmedCrop = pending_->crop;
                result.confirmedUnits = pending_->units;
                pending_.reset();
            } else if (std::chrono::duration<double>(Clock::now() - pending_->sent).count() < confirmWait) {
                result.outcome = Outcome::Wait;
                return result;
            } else {
                result.refusedCrop = pending_->crop;
                failed_.insert(pending_->crop);
                pending_.reset();
            }
        }
        const Building* target{};
        for (const auto& mill : mills)
            if (static_cast<int>(QueueItems(r, mill.data).size()) < MaxQueue(r, module, mill.id)) { target = &mill; break; }
        if (!target) {
            result.outcome = Outcome::Full;
            result.sleepSeconds = NextFinish(r, mills, now);
            return result;
        }
        for (const auto& job : jobs) {
            const auto entry = byCrop_.find(job.crop);
            if (entry == byCrop_.end() || entry->second.locked || failed_.contains(job.crop) || job.units == 0) continue;
            const auto stock = Have(r, bag, job.crop);
            int units = entry->second.per > 0 ? (stock - std::max(0, reserve)) / entry->second.per : 0;
            std::int32_t product = entry->second.product;
            const auto limit = r.Value<std::int32_t>(Call(r, module, "GetMaxCanProductNum", "System.Int32", {"System.Int32"}, {&product}));
            units = std::min(units, limit > 0 ? limit : Int(r, Row(r, "TDProducts", product), "get_numberLimit"));
            if (job.units > 0) units = std::min(units, job.units);
            if (units <= 0) continue;
            const auto queued = static_cast<int>(QueueItems(r, target->data).size());
            Cook(r, module, target->guid, static_cast<std::uint32_t>(entry->second.recipe), static_cast<std::uint32_t>(units),
                static_cast<std::uint32_t>(job.crop), static_cast<std::uint32_t>(entry->second.per));
            pending_ = Pending{job.crop, units, stock, target->guid, queued, Clock::now()};
            result.outcome = Outcome::Sent;
            result.sentCrop = job.crop;
            result.sentUnits = units;
            return result;
        }
        result.outcome = Outcome::Idle;
        result.sleepSeconds = NextFinish(r, mills, now);
        return result;
    }

private:
    struct Entry { int recipe{}, per{}, product{}; bool locked{}; };
    struct Pending {
        int crop{}, units{}, before{};
        std::uint32_t guid{};
        int queued{};
        Clock::time_point sent;
    };
    static bool CanReward(Runtime& r, Object* build) { return r.Value<bool>(Call(r, build, "CanReward", "System.Boolean")); }
    // TDProducts.rewardId is "type#item#count"; the item is the product's output.
    static int Reward(Runtime& r, int product) {
        auto* row = Row(r, "TDProducts", product);
        const auto reward = row ? Text(r, Call(r, row, "get_rewardId", "System.String")) : std::string{};
        const auto first = reward.find('#');
        if (first == std::string::npos) return 0;
        const auto second = reward.find('#', first + 1);
        try { return std::stoi(reward.substr(first + 1, second == std::string::npos ? std::string::npos : second - first - 1)); }
        catch (...) { return 0; }
    }
    // A mill is collected once its whole queue is done, never halfway.
    static int Collect(Runtime& r, Object* module, const std::vector<Building>& mills, double now) {
        int collected{};
        for (const auto& mill : mills) {
            const auto queue = Progress(r, mill.data, now);
            if (queue.left != 0 || queue.done <= 0 || !CanReward(r, mill.data)) continue;
            auto guid = mill.guid;
            r.Invoke(r.Method(ProductModule, "ReqProductFinish", "System.Void",
                {"System.UInt32", "System.Action<System.Int32,Protocal.Cs.SCProductFinish>"}), module, {&guid, nullptr});
            ++collected;
        }
        return collected;
    }
    static int NextFinish(Runtime& r, const std::vector<Building>& mills, double now) {
        double best{};
        for (const auto& mill : mills) {
            const auto queue = Progress(r, mill.data, now);
            if (queue.left > 0 && (best == 0 || queue.seconds < best)) best = std::max(queue.seconds, 1.0);
        }
        return static_cast<int>(std::ceil(best));
    }
    static Object* Units(Runtime& r, std::uint32_t value) {
        auto* array = r.Array(r.Class("System.UInt32"), 1);
        r.ArraySet(array, 0, r.Box(value));
        return array;
    }
    static void Cook(Runtime& r, Object* module, std::uint32_t building, std::uint32_t recipe, std::uint32_t units,
                     std::uint32_t crop, std::uint32_t per) {
        r.Invoke(r.Method(ProductModule, "ReqCook", "System.Void",
            {"System.UInt32", "System.UInt32", "System.UInt32", "System.UInt32[]", "System.UInt32[]", "System.Action<System.Int32>"}),
            module, {&building, &recipe, &units, Units(r, crop), Units(r, per), nullptr});
    }
    std::map<int, Entry> byCrop_;
    std::set<int> failed_;
    std::optional<Pending> pending_;
};
} // namespace cabbird::plugins::mill
