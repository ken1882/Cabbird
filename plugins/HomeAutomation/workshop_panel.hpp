#pragma once

#include "cabbird/plugin_support/spatial.hpp"
#include "home_native.hpp"
#include "mill_native.hpp"

#include <atomic>
#include <iterator>
#include <memory>
#include <mutex>

namespace cabbird::plugins::workshop {
using sdk::StringView;

enum class Station { Table, Workshop };

class Panel final {
    using Runtime = native::Runtime;
    using Object = native::Object;
    using Clock = std::chrono::steady_clock;
    using Localizer = sdk::Localizer;

    static constexpr std::int32_t kMaxUnits = 100000;
    static constexpr auto kTickInterval = std::chrono::seconds(1);
    static constexpr auto kConfirmWait = std::chrono::seconds(15);
    static constexpr auto kGroup = "Lens.Gameplay.Home.HomeBuildGroupType";
    static constexpr auto kLangString = "Lens.Gameplay.Modules.BigWorld.Config.LangString";

    struct Settings {
        std::int32_t building{}, product{}, units{1};
        bool operator==(const Settings&) const = default;
    };
    struct Recipe {
        std::int32_t building{}, product{};
        std::string label;
    };
    enum class Action { Refresh, Start, Stop, Claim };
    struct Command { Action action; Settings settings; };
    enum class Status { Idle, NoStation, NoRecipes, Waiting, Complete, CannotCraft, Unconfirmed, ClaimUnconfirmed, Unavailable };
    struct View {
        std::shared_ptr<const std::vector<Recipe>> recipes;
        Status status{};
        std::int32_t ordered{}, target{};
        std::uint64_t slots{}, crafting{}, ready{}, claimed{};
        bool running{}, hasStation{}, canClaim{}, claimPending{};
    };
    struct Order {
        std::uint32_t guid{}, product{}, crafting{}, ready{};
    };
    struct StationQueue {
        mill::Building build;
        std::int32_t goodsTab{};
        std::vector<Order> goods;
    };
    struct Pending {
        std::uint32_t building{};
        std::int32_t units{};
        std::vector<std::uint32_t> prior;
        Clock::time_point deadline;
    };
    struct Run {
        Settings settings;
        std::optional<Pending> pending;
    };
    struct Claim {
        std::uint32_t building{};
        std::vector<Order> orders;
        Clock::time_point deadline;
    };

public:
    explicit Panel(Station station) : station_(station) {}

    CabbirdStatusV1 Bind(const CabbirdHostApiV1* host, const Localizer& text, const CabbirdCoreServiceV1* core,
                        const Panel* legacy = nullptr) {
        text_ = &text;
        core_ = core;
        const Json id{{"type", "integer"}, {"minimum", 0}, {"maximum", INT32_MAX}};
        const Json units{{"type", "integer"}, {"minimum", 1}, {"maximum", kMaxUnits}};
        const auto status = config_.Bind(host, station_ == Station::Table ? "home-automation-crafting-table"
                                                                        : "home-automation-crafting-workshop",
            ObjectSchema({{"building", id}, {"product", id}, {"units", units}}));
        if (!Succeeded(status)) return status;
        try {
            if (const auto saved = config_.Read()) {
                const Settings loaded{saved->at("building").get<std::int32_t>(),
                    saved->at("product").get<std::int32_t>(), saved->at("units").get<std::int32_t>()};
                if (loaded.building >= 0 && loaded.product >= 0 && loaded.units >= 1 && loaded.units <= kMaxUnits)
                    settings_ = loaded;
            } else if (legacy) settings_ = legacy->settings_;
        } catch (const std::exception& error) { Log(error.what()); }
        return sdk::Ok();
    }

    void Update(const CabbirdIl2CppServiceV2* il2cpp) {
        {
            std::scoped_lock lock(mutex_);
            work_ = std::exchange(command_, std::nullopt);
        }
        if (work_ && work_->action == Action::Stop) {
            Halt(Status::Idle);
        } else {
            if (!work_ && (Clock::now() < nextTick_ ||
                (!run_ && !claim_ && (view_.status == Status::Unavailable || !drawn_.exchange(false))))) return;
            nextTick_ = Clock::now() + kTickInterval;
            const auto status = il2cpp->with_runtime_v2(il2cpp->user, GameWork, this);
            if (!Succeeded(status)) Unavailable("Workshop Game callback unavailable");
        }
        work_.reset();
        std::scoped_lock lock(mutex_);
        shared_ = view_;
    }

    void Cleanup() {
        run_.reset();
        claim_.reset();
        work_.reset();
        owner_ = 0;
        view_ = {};
        metadata_ = {};
        std::scoped_lock lock(mutex_);
        command_.reset();
        shared_ = {};
    }

    bool Stop() noexcept { return config_.Stop(); }

    void Draw(const CabbirdUiServiceV1* ui) {
        if (!ui->input_uint32 || !ui->begin_child || !ui->end_child || !ui->same_line) return;
        drawn_.store(true);
        if (!opened_) {
            opened_ = true;
            Send(Action::Refresh);
        }
        View shown;
        { std::scoped_lock lock(mutex_); shown = shared_; }
        const auto before = settings_;
        if (Button(ui, text_->Text("workshop.refresh", "Refresh recipes"), !shown.running)) Send(Action::Refresh);
        ui->same_line(ui->user, 0, 0);
        if (shown.running) {
            if (Button(ui, text_->Text("workshop.stop", "Stop"))) Send(Action::Stop);
        } else {
            const bool selected = shown.recipes && std::any_of(shown.recipes->begin(), shown.recipes->end(),
                [&](const Recipe& recipe) { return Selected(recipe); });
            if (Button(ui, text_->Text("workshop.start", "Start crafting"), shown.hasStation && selected))
                Send(Action::Start);
            auto units = static_cast<std::uint32_t>(settings_.units);
            if (ui->input_uint32(ui->user, StringView(text_->Text("workshop.quantity", "Craft quantity")), &units, 1, 10))
                settings_.units = static_cast<std::int32_t>(std::clamp(units, 1U, static_cast<std::uint32_t>(kMaxUnits)));
        }
        DrawStatus(ui, shown);
        if (shown.hasStation) {
            const auto slots = std::to_string(shown.slots), crafting = std::to_string(shown.crafting);
            const auto ready = std::to_string(shown.ready), claimed = std::to_string(shown.claimed);
            const std::string_view args[]{slots, crafting, ready, claimed};
            ui->text(ui->user, StringView(text_->Format("workshop.queue",
                "Available slots {0} / Crafting {1} / Ready to claim {2} / Claimed this session {3}", args)));
            if (Button(ui, text_->Text("workshop.claim", "Claim completed goods"), shown.canClaim && !shown.claimPending))
                Send(Action::Claim);
        }
        if (shown.recipes) {
            const bool visible = ui->begin_child(ui->user, StringView("workshop-recipes"), 0, 0, 0) != 0;
            struct End { const CabbirdUiServiceV1* ui; ~End() { ui->end_child(ui->user); } } end{ui};
            if (visible) {
                for (const auto& recipe : *shown.recipes) {
                    const std::string_view args[]{recipe.label};
                    const auto label = Selected(recipe)
                        ? text_->Format("workshop.selected", "Selected: {0}", args) : recipe.label;
                    const auto id = label + "###workshop-recipe-" + std::to_string(recipe.building) + "/" + std::to_string(recipe.product);
                    if (Button(ui, id, !shown.running)) {
                        settings_.building = recipe.building;
                        settings_.product = recipe.product;
                    }
                }
            }
        }
        if (settings_ != before && !config_.Queue({{"building", settings_.building}, {"product", settings_.product},
                                                 {"units", settings_.units}}))
            Log("Workshop settings could not be queued for saving");
    }

private:
    bool Selected(const Recipe& recipe) const {
        return settings_.building == recipe.building && settings_.product == recipe.product;
    }
    static bool Button(const CabbirdUiServiceV1* ui, std::string_view label, bool enabled = true) {
        return ui->button_enabled(ui->user, StringView(label), 0, 0, enabled) != 0;
    }
    void DrawStatus(const CabbirdUiServiceV1* ui, const View& shown) const {
        std::string message;
        switch (shown.status) {
            case Status::Idle: break;
            case Status::NoStation: message = text_->Text("workshop.no_station", "No station of this type in the home"); break;
            case Status::NoRecipes: message = text_->Text("workshop.no_recipes", "No unlocked fixed-material Goods recipes"); break;
            case Status::Waiting: message = text_->Text("workshop.waiting", "Waiting for a free production slot"); break;
            case Status::Complete: message = text_->Text("workshop.complete", "All orders queued"); break;
            case Status::CannotCraft: message = text_->Text("workshop.cannot_craft", "Check the recipe, materials, and station requirements"); break;
            case Status::Unconfirmed: message = text_->Text("workshop.unconfirmed", "Order unconfirmed. Check the production queue before restarting"); break;
            case Status::ClaimUnconfirmed: message = text_->Text("workshop.claim_unconfirmed", "Claim unconfirmed. Check the production queue"); break;
            case Status::Unavailable: message = text_->Text("workshop.unavailable", "Crafting unavailable. Check the log"); break;
        }
        if (!message.empty()) ui->text(ui->user, StringView(message));
        if (shown.target > 0) {
            const auto ordered = std::to_string(shown.ordered), target = std::to_string(shown.target);
            const std::string_view args[]{ordered, target};
            ui->text(ui->user, StringView(text_->Format("workshop.progress", "Queued {0}/{1}", args)));
        }
    }
    void Send(Action action) {
        std::scoped_lock lock(mutex_);
        command_ = Command{action, settings_};
    }
    void Log(std::string_view message) const {
        std::string line(station_ == Station::Table ? "cabbird.home-automation crafting table: "
                                                   : "cabbird.home-automation workshop: ");
        line += message;
        core_->log(core_->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(line));
    }
    void Halt(Status status) {
        run_.reset();
        view_.running = false;
        view_.status = status;
    }
    void Unavailable(std::string_view reason) {
        if (view_.status != Status::Unavailable) Log(reason);
        Halt(Status::Unavailable);
        view_.recipes.reset();
        view_.hasStation = false;
        if (claim_ && Clock::now() >= claim_->deadline) claim_.reset();
    }
    static std::string Name(Runtime& r, Object* row) {
        auto* name = row ? mill::Call(r, row, "get_name", kLangString) : nullptr;
        return name ? mill::Text(r, mill::Call(r, name, "get_value", "System.String")) : std::string{};
    }
    static std::int32_t GoodsTab(Runtime& r, std::int32_t building) {
        auto* row = mill::Row(r, "TDHomeBuildingProduction", building);
        if (!row) return 0;
        for (const auto tab : r.Ints(mill::Call(r, row, "get_tab",
                 "System.Collections.Generic.List<System.Int32>"), 64)) {
            const auto name = Name(r, mill::Row(r, "TDCommonTab", tab));
            // Match the game's own Goods tab label.
            if (name == "\u5546\u54c1" || name == "Goods" || name == "GOODS") return tab;
        }
        return 0;
    }
    static Object* GoodsProduct(Runtime& r, std::int32_t product, std::int32_t tab) {
        if (!tab) return nullptr;
        auto* row = mill::Row(r, "TDProducts", product);
        return row && mill::Int(r, row, "get_tabId") == tab ? row : nullptr;
    }
    static std::vector<Object*> Configs(Runtime& r, Object* module, std::int32_t building, std::int32_t tab) {
        return r.Items(mill::Call(r, module, "GetProductDataListForPageProduct",
            "System.Collections.Generic.List<Lens.Gameplay.UI.Home.ProductConfigData>",
            {"System.Int32", "System.Int32"}, {&building, &tab}), 1024);
    }
    static bool FixedRecipe(Runtime& r, Object* config, std::int32_t product, std::int32_t tab) {
        if (product <= 0 || r.Read<bool>(config, "IsFood", "System.Boolean") ||
            r.Read<bool>(config, "IsLock", "System.Boolean") || r.Read<bool>(config, "OverLimit", "System.Boolean"))
            return false;
        auto* row = GoodsProduct(r, product, tab);
        return row && r.Ints(mill::Call(r, row, "get_materialSelect",
            "System.Collections.Generic.List<System.Int32>"), 256).empty();
    }
    std::vector<StationQueue> ReadQueues(Runtime& r, Object* module, const std::vector<mill::Building>& builds) {
        view_.hasStation = !builds.empty();
        view_.slots = view_.crafting = view_.ready = 0;
        view_.canClaim = false;
        std::vector<StationQueue> queues;
        std::map<std::int32_t, std::int32_t> tabs;
        for (const auto& build : builds) {
            const auto [tab, inserted] = tabs.try_emplace(build.id, 0);
            if (inserted) tab->second = GoodsTab(r, build.id);
            StationQueue queue{build, tab->second, {}};
            const auto orders = mill::QueueItems(r, build.data);
            const auto capacity = std::max(0, mill::MaxQueue(r, module, build.id));
            view_.slots += static_cast<std::uint64_t>(std::max(0, capacity - static_cast<int>(orders.size())));
            for (auto* order : orders) {
                if (!order || !queue.goodsTab) continue;
                const auto product = r.Read<std::uint32_t>(order, "productId", "System.UInt32");
                if (!GoodsProduct(r, static_cast<std::int32_t>(product), queue.goodsTab)) continue;
                auto& goods = queue.goods.emplace_back(Order{r.Read<std::uint32_t>(order, "guid", "System.UInt32"), product,
                    r.Read<std::uint32_t>(order, "totalCount", "System.UInt32"),
                    r.Read<std::uint32_t>(order, "finishCount", "System.UInt32")});
                view_.crafting += goods.crafting;
                view_.ready += goods.ready;
                view_.canClaim |= goods.guid != 0 && goods.crafting == 0 && goods.ready != 0;
            }
            queues.push_back(std::move(queue));
        }
        return queues;
    }
    void Refresh(Runtime& r, Object* module, const std::vector<StationQueue>& queues) {
        view_.status = Status::Idle;
        view_.ordered = view_.target = 0;
        view_.recipes.reset();
        if (queues.empty()) { view_.status = Status::NoStation; return; }
        auto recipes = std::make_shared<std::vector<Recipe>>();
        std::set<std::int32_t> seen;
        for (const auto& queue : queues) {
            const auto id = queue.build.id;
            if (!queue.goodsTab || !seen.insert(id).second) continue;
            auto station = Name(r, mill::Row(r, "TDHomeBuilding", id));
            if (station.empty()) station = std::to_string(id);
            for (auto* config : Configs(r, module, id, queue.goodsTab)) {
                if (!config) continue;
                const auto product = r.Read<std::int32_t>(config, "ProductId", "System.Int32");
                if (!FixedRecipe(r, config, product, queue.goodsTab)) continue;
                auto label = mill::Text(r, r.Read<Object*>(config, "ItemName", "System.String"));
                if (label.empty()) label = std::to_string(product);
                recipes->push_back({id, product, station + " / " + label});
            }
        }
        if (recipes->empty()) view_.status = Status::NoRecipes;
        view_.recipes = std::move(recipes);
    }
    void Begin(const Settings& settings) {
        run_ = Run{settings, std::nullopt};
        view_.ordered = 0;
        view_.target = settings.units;
        view_.running = true;
        view_.status = Status::Idle;
    }
    void Confirm(const std::vector<StationQueue>& queues) {
        auto& pending = *run_->pending;
        const auto queue = std::find_if(queues.begin(), queues.end(),
            [&](const auto& item) { return item.build.guid == pending.building; });
        if (queue != queues.end()) {
            for (const auto& order : queue->goods) {
                if (order.product != static_cast<std::uint32_t>(run_->settings.product) || order.guid == 0 ||
                    std::find(pending.prior.begin(), pending.prior.end(), order.guid) != pending.prior.end()) continue;
                view_.ordered += pending.units;
                run_->pending.reset();
                if (view_.ordered == view_.target) Halt(Status::Complete);
                return;
            }
        }
        if (Clock::now() >= pending.deadline) {
            Log("Workshop order did not appear in the production queue");
            Halt(Status::Unconfirmed);
        }
    }
    void Advance(Runtime& r, Object* module, const std::vector<StationQueue>& queues) {
        if (run_->pending) { Confirm(queues); return; }
        auto product = run_->settings.product;
        const auto building = run_->settings.building;
        const auto station = std::find_if(queues.begin(), queues.end(), [&](const auto& queue) {
            return queue.build.id == building && queue.goodsTab != 0;
        });
        if (station == queues.end()) {
            Halt(queues.empty() ? Status::NoStation : Status::CannotCraft);
            return;
        }
        const auto configs = Configs(r, module, building, station->goodsTab);
        const bool recipeAvailable = std::any_of(configs.begin(), configs.end(), [&](Object* config) {
            return config && r.Read<std::int32_t>(config, "ProductId", "System.Int32") == product &&
                FixedRecipe(r, config, product, station->goodsTab);
        });
        if (!recipeAvailable) { Halt(Status::CannotCraft); return; }
        const auto available = r.Value<std::int32_t>(mill::Call(r, module, "GetMaxCanProductNum",
            "System.Int32", {"System.Int32"}, {&product}));
        const auto units = std::min(run_->settings.units - view_.ordered, available);
        if (units <= 0) { Halt(Status::CannotCraft); return; }
        bool canWork = false;
        for (const auto& queue : queues) {
            const auto& build = queue.build;
            if (build.id != building || !build.guid) continue;
            auto guid = build.guid;
            const auto needsPet = r.Value<bool>(mill::Call(r, module, "GetIsHomeWorkBuildingNeedPet",
                "System.Boolean", {"System.UInt32"}, {&guid}));
            if (needsPet && !r.Value<bool>(mill::Call(r, module, "IsBuildingHasPet",
                "System.Boolean", {"System.UInt32"}, {&guid}))) continue;
            canWork = true;
            if (!r.Value<bool>(mill::Call(r, module, "CheckProduceQueueAvaliable",
                "System.Boolean", {"System.UInt32"}, {&guid}))) continue;
            std::vector<std::uint32_t> prior;
            for (const auto& order : queue.goods) prior.push_back(order.guid);
            auto id = static_cast<std::uint32_t>(product), count = static_cast<std::uint32_t>(units);
            auto* materials = r.Array(r.Class("System.UInt32"), 0);
            r.Invoke(r.Method(mill::ProductModule, "ReqNormalProductStart", "System.Void",
                {"System.UInt32", "System.UInt32", "System.UInt32", "System.UInt32[]", "System.Action<System.Int32>"}),
                module, {&guid, &id, &count, materials, nullptr});
            run_->pending = Pending{guid, units, std::move(prior), Clock::now() + kConfirmWait};
            view_.status = Status::Idle;
            return;
        }
        if (canWork) view_.status = Status::Waiting;
        else Halt(Status::CannotCraft);
    }
    void ClaimReady(Runtime& r, Object* module, const std::vector<StationQueue>& queues) {
        for (const auto& queue : queues) {
            Claim claim{queue.build.guid, {}, Clock::now() + kConfirmWait};
            std::copy_if(queue.goods.begin(), queue.goods.end(), std::back_inserter(claim.orders),
                [](const Order& order) { return order.guid && order.crafting == 0 && order.ready != 0; });
            if (!claim.building || claim.orders.empty()) continue;
            auto* guids = r.Array(r.Class("System.UInt32"), claim.orders.size());
            for (std::size_t i = 0; i < claim.orders.size(); ++i)
                r.ArraySet(guids, i, r.Box(claim.orders[i].guid));
            r.Invoke(r.Method(mill::ProductModule, "ReqProductFinishByPGuidList", "System.Void",
                {"System.UInt32", "System.UInt32[]", "System.Action<System.Int32,Protocal.Cs.SCProductFinish>"}),
                module, {&claim.building, guids, nullptr});
            claim_ = std::move(claim);
            return;
        }
    }
    void ObserveClaim(const std::vector<StationQueue>& queues) {
        if (!claim_) return;
        const auto station = std::find_if(queues.begin(), queues.end(), [&](const auto& queue) {
            return queue.build.guid == claim_->building && queue.goodsTab != 0;
        });
        if (station != queues.end()) {
            for (auto& claim : claim_->orders) {
                const auto order = std::find_if(station->goods.begin(), station->goods.end(),
                    [&](const Order& item) { return item.guid == claim.guid; });
                const auto remaining = order == station->goods.end() ? 0U : order->ready;
                if (remaining >= claim.ready) continue;
                view_.claimed += claim.ready - remaining;
                claim.ready = remaining;
            }
            if (std::all_of(claim_->orders.begin(), claim_->orders.end(), [](const Order& order) { return order.ready == 0; })) {
                claim_.reset();
                return;
            }
        }
        if (Clock::now() >= claim_->deadline) {
            claim_.reset();
            view_.status = Status::ClaimUnconfirmed;
            Log("Crafting claim did not clear the ready goods in the production queue");
        }
    }
    void Tick(Runtime& r) {
        const auto owner = home::Owner(r);
        native::Require(owner != 0, "Local player unavailable");
        const bool accountChanged = owner != owner_;
        if (accountChanged) {
            if (owner_ != 0) work_.reset();
            owner_ = owner;
            run_.reset();
            claim_.reset();
            view_ = {};
        }
        auto* store = mill::Store(r);
        const auto group = r.Enum(kGroup, station_ == Station::Table ? "TABLE_WORK_BENCH" : "SHOP_WORK");
        const auto builds = mill::FindProductionBuildings(r, store, {group});
        auto* module = builds.empty() ? nullptr : mill::Products(r, store);
        const bool hadStation = view_.hasStation;
        const auto queues = ReadQueues(r, module, builds);
        ObserveClaim(queues);
        if (!run_ && (accountChanged || hadStation != view_.hasStation || (work_ && work_->action == Action::Refresh)))
            Refresh(r, module, queues);
        if (work_ && work_->action == Action::Start && !run_) Begin(work_->settings);
        if (work_ && work_->action == Action::Claim && !claim_) ClaimReady(r, module, queues);
        view_.claimPending = claim_.has_value();
        if (run_) Advance(r, module, queues);
    }
    static CabbirdStatusV1 CABBIRD_CALL GameWork(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
        auto& panel = *static_cast<Panel*>(raw);
        try {
            native::Require(api != nullptr, "Workshop IL2CPP API unavailable");
            Runtime runtime(*api, &panel.metadata_);
            panel.Tick(runtime);
            return sdk::Ok();
        } catch (const std::exception& error) {
            try { panel.Unavailable(error.what()); return sdk::Ok(); } catch (...) {}
        } catch (...) {}
        return cabbird::plugins::Status(CABBIRD_STATUS_V1_FAILED);
    }

    Station station_;
    const Localizer* text_{};
    const CabbirdCoreServiceV1* core_{};
    ConfigStore config_;
    Settings settings_;
    bool opened_{};
    std::atomic_bool drawn_{};
    std::mutex mutex_;
    std::optional<Command> command_, work_;
    View shared_, view_;
    native::Cache metadata_;
    std::uint32_t owner_{};
    std::optional<Run> run_;
    std::optional<Claim> claim_;
    Clock::time_point nextTick_;
};
}  // namespace cabbird::plugins::workshop
