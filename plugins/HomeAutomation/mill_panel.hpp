#pragma once

// Stone mill tab: turns crops into the mill's (製粉所) flours, pastes and sauces.
// Recipes come from the game's own production list of the mill (multi-quality recipes only, so the
// salt made from ore is left out); a crop of one quality makes the product of the same quality.
// Two modes: a manual target per crop (units of product), or every crop the black/white list allows.
// The mill queue is filled one order at a time and finished output is collected (mill_native.hpp).
// The item tab lists the home items in the bag with their ids.
// Bind in Load, Draw in Render, Update and Cleanup in Game, Stop in Lifecycle.
#include "mill_native.hpp"
#include "cabbird/plugin_support/spatial.hpp"
#include "cabbird/sdk/localization.hpp"
#include "cabbird/sdk/profile.hpp"
#include "cabbird/sdk/services/il2cpp.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cabbird::plugins::mill {
using namespace std::chrono_literals;
using sdk::Localizer;
using sdk::StringView;

struct QueueEntry {
    int crop{};
    int units{};
    bool operator==(const QueueEntry&) const = default;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(QueueEntry, crop, units)

struct Settings {
    int mode{0};      // 0 manual targets, 1 black/white list
    int listMode{0};  // 0 blacklist (process everything not listed), 1 whitelist (only listed)
    std::vector<int> listed;
    std::vector<QueueEntry> queue;
    int reserve{0};   // crops of each kind always kept
    int autoCollect{1};
    int keepWatching{1};  // list mode: keep running and process new harvests
    float interval{2.f};     // seconds between two checks of the mill
    float confirmWait{5.f};  // seconds an order may take before it counts as refused
    bool operator==(const Settings&) const = default;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Settings, mode, listMode, listed, queue, reserve, autoCollect,
                                                keepWatching, interval, confirmWait)

class Panel final {
    static constexpr std::size_t kFilterCapacity = 64;
    static constexpr std::size_t kLogLines = 60;
    static constexpr std::size_t kMaximumEntries = 256;
    static constexpr std::int64_t kMaximumItem = 99999999, kMaximumUnits = 100000, kMaximumReserve = 100000;
    static constexpr int kLongestSleep = 600;  // seconds; a run re-checks the mill at least this often
    struct Range2 { float low, high; };
    static constexpr Range2 kInterval{1.f, 30.f}, kConfirmWait{2.f, 30.f};

    enum class Kind { Start, Stop, Refresh, Items };
    struct Command {
        Kind kind{};
        Settings settings;  // Start: the settings of this run
    };
    struct Shared {
        bool running{};
        std::vector<Recipe> recipes;
        std::vector<Item> items;
        std::vector<Mill> mills;
        bool noMill{};
        std::map<int, int> remaining;  // manual mode: crop -> units still to order
        std::uint64_t ordered{}, collects{};
        std::string error;
        std::deque<std::string> log;
        std::uint64_t version{};
    };

public:
    CabbirdStatusV1 Bind(const CabbirdHostApiV1* host, const Localizer& text, const CabbirdCoreServiceV1* core) {
        text_ = &text;
        core_ = core;
        const auto status = config_.Bind(host, "home-automation-mill", Schema());
        if (!Succeeded(status)) return status;
        try {
            if (const auto json = config_.Read()) {
                auto loaded = json->get<Settings>();
                if (Valid(loaded)) settings_ = std::move(loaded);
            }
        } catch (...) {
            Log("invalid saved mill settings; using defaults");
        }
        const auto profile = sdk::LoadProfile(sdk::Host(host), "compatibility.profile.json",
            {"ap", "GameAssembly.dll", "il2cpp", "cabbird.home.mill.v1"});
        if (profile) {
            try {
                const auto& value = profile.value();
                layout_ = {static_cast<std::int32_t>(value.Value("millGroupId", INT32_MAX)),
                           static_cast<std::int32_t>(value.Value("itemTypeLow", INT32_MAX)),
                           static_cast<std::int32_t>(value.Value("itemTypeHigh", INT32_MAX))};
            } catch (const std::exception& error) { layoutError_ = error.what(); }
        } else layoutError_ = profile.error();
        return sdk::Ok();
    }

    // Game domain.
    void Update(const CabbirdIl2CppServiceV2* il2cpp) {
        {
            std::scoped_lock guard(lock_);
            work_.insert(work_.end(), inbox_.begin(), inbox_.end());
            inbox_.clear();
        }
        if (work_.empty() && !(running_ && Clock::now() >= nextTick_)) return;
        static_cast<void>(il2cpp->with_runtime_v2(il2cpp->user, Work, this));
        std::scoped_lock guard(lock_);
        status_ = local_;
    }
    void Cleanup() {
        running_ = false;
        work_.clear();
        native_.Reset();
        local_.running = false;
        ++local_.version;
        std::scoped_lock guard(lock_);
        inbox_.clear();
        status_ = local_;
    }

    // Render domain.
    void Draw(const CabbirdUiServiceV1* ui) {
        // The mill page needs more of the UI table than the feature page checks.
        if (!ui->begin_tab_bar || !ui->end_tab_bar || !ui->begin_tab_item || !ui->end_tab_item || !ui->begin_table ||
            !ui->table_next_row || !ui->table_next_column || !ui->end_table || !ui->begin_child || !ui->end_child ||
            !ui->button || !ui->button_enabled || !ui->checkbox || !ui->filter_match || !ui->input_text || !ui->input_uint32 ||
            !ui->same_line || !ui->separator || !ui->set_next_item_width || !ui->slider_float || !ui->text || !ui->text_wrapped)
            return;
        ui_ = ui;
        Exchange();
        const auto before = settings_;
        DrawContent();
        if (settings_ == before) return;
        if (!Valid(settings_)) {
            settings_ = before;
            return;
        }
        if (!config_.Queue(Json(settings_))) Log("mill settings could not be queued for saving");
    }

    // Lifecycle domain.
    bool Stop() { return config_.Stop(); }

private:
    static Json IntegerSchema(std::int64_t low, std::int64_t high) {
        return {{"type", "integer"}, {"minimum", low}, {"maximum", high}};
    }
    static Json Schema() {
        const Json entry = ObjectSchema({{"crop", IntegerSchema(1, kMaximumItem)}, {"units", IntegerSchema(1, kMaximumUnits)}});
        return ObjectSchema({{"mode", IntegerSchema(0, 1)}, {"listMode", IntegerSchema(0, 1)},
                             {"listed", {{"type", "array"}, {"maxItems", kMaximumEntries}, {"items", IntegerSchema(1, kMaximumItem)}}},
                             {"queue", {{"type", "array"}, {"maxItems", kMaximumEntries}, {"items", entry}}},
                             {"reserve", IntegerSchema(0, kMaximumReserve)}, {"autoCollect", ToggleSchema()},
                             {"keepWatching", ToggleSchema()}, {"interval", NumberSchema(kInterval.low, kInterval.high)},
                             {"confirmWait", NumberSchema(kConfirmWait.low, kConfirmWait.high)}});
    }
    static bool Valid(const Settings& s) {
        const auto item = [](int id) { return id >= 1 && id <= kMaximumItem; };
        return (s.mode == 0 || s.mode == 1) && (s.listMode == 0 || s.listMode == 1) && s.listed.size() <= kMaximumEntries &&
               std::all_of(s.listed.begin(), s.listed.end(), item) && s.queue.size() <= kMaximumEntries &&
               std::all_of(s.queue.begin(), s.queue.end(),
                           [&](const QueueEntry& e) { return item(e.crop) && e.units >= 1 && e.units <= kMaximumUnits; }) &&
               s.reserve >= 0 && s.reserve <= kMaximumReserve && Toggle(s.autoCollect) && Toggle(s.keepWatching) &&
               Range(s.interval, kInterval.low, kInterval.high) && Range(s.confirmWait, kConfirmWait.low, kConfirmWait.high);
    }

    std::string T(std::string_view key, std::string_view english) const { return text_->Text(key, english); }
    std::string F(std::string_view key, std::string_view english, std::initializer_list<std::string_view> arguments) const {
        return text_->Format(key, english, std::span<const std::string_view>(arguments.begin(), arguments.size()));
    }
    void Log(std::string_view message) const noexcept {
        if (!core_ || !core_->log) return;
        try {
            const auto line = "HomeAutomation: " + std::string(message);
            core_->log(core_->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(line));
        } catch (...) {}
    }
    static std::string Label(int id, const std::string& name) { return name.empty() ? std::to_string(id) : name; }

    // ------------------------------------------------------------------------------------------
    // Game domain

    void Note(std::string line) {
        const auto now = std::time(nullptr);
        std::tm local{};
        char stamp[16]{};
        if (localtime_s(&local, &now) == 0 && std::strftime(stamp, sizeof(stamp), "%H:%M:%S  ", &local) > 0)
            line.insert(0, stamp);
        local_.log.push_back(std::move(line));
        while (local_.log.size() > kLogLines) local_.log.pop_front();
    }
    void ReadRecipes(Runtime& r) { local_.recipes = native_.Recipes(r, layout_); }
    void ReadMills(Runtime& r) {
        local_.mills = native_.Status(r, layout_);
        local_.noMill = local_.mills.empty();
    }
    void ReadItems(Runtime& r) {
        auto items = native_.Items(r, layout_);
        std::sort(items.begin(), items.end(),
                  [](const Item& a, const Item& b) { return a.type != b.type ? a.type < b.type : a.id < b.id; });
        local_.items = std::move(items);
    }
    static const Crop* FindCrop(const Shared& s, int crop) {
        for (const auto& recipe : s.recipes)
            for (const auto& entry : recipe.crops)
                if (entry.crop == crop) return &entry;
        return nullptr;
    }
    std::string CropLabel(int crop) const {
        const auto* entry = FindCrop(local_, crop);
        return Label(crop, entry ? entry->cropName : std::string{});
    }
    std::string ProductLabel(int crop) const {
        const auto* entry = FindCrop(local_, crop);
        return entry ? Label(entry->out, entry->outName) : std::string{"?"};
    }
    static bool Listed(const Settings& s, int crop) {
        return std::find(s.listed.begin(), s.listed.end(), crop) != s.listed.end();
    }
    // In table order; units -1 = as many as the stock allows.
    std::vector<Job> Jobs() const {
        std::vector<Job> jobs;
        for (const auto& recipe : local_.recipes) {
            if (recipe.locked) continue;
            for (const auto& entry : recipe.crops) {
                int units = 0;
                if (run_.mode == 0) {
                    const auto it = local_.remaining.find(entry.crop);
                    units = it == local_.remaining.end() ? 0 : it->second;
                } else {
                    units = Listed(run_, entry.crop) == (run_.listMode == 1) ? -1 : 0;
                }
                if (units != 0) jobs.push_back({entry.crop, units});
            }
        }
        return jobs;
    }
    void Halt(std::string message) {
        running_ = false;
        if (!message.empty()) Note(std::move(message));
    }
    void Begin(Runtime& r, const Settings& settings) {
        run_ = settings;
        native_.Reset();
        ReadRecipes(r);
        local_.remaining.clear();
        if (run_.mode == 0)
            for (const auto& entry : run_.queue)
                if (entry.units > 0) local_.remaining[entry.crop] += entry.units;
        local_.ordered = local_.collects = 0;
        running_ = true;
        nextTick_ = {};
        Note(run_.mode == 0 ? T("mill.log.start_queue", "Started: manual targets")
                            : T("mill.log.start_list", "Started: black/white list"));
    }
    void Tick(Runtime& r) {
        const auto result = native_.Tick(r, layout_, Jobs(), run_.reserve, run_.autoCollect != 0, run_.confirmWait);
        local_.collects += static_cast<std::uint64_t>(std::max(0, result.collected));
        if (const int crop = result.confirmedCrop; crop > 0) {
            const int units = result.confirmedUnits;
            local_.ordered += static_cast<std::uint64_t>(std::max(0, units));
            if (run_.mode == 0) {
                auto it = local_.remaining.find(crop);
                if (it != local_.remaining.end() && (it->second -= units) <= 0) local_.remaining.erase(it);
            }
            Note(F("mill.log.ordered", "Ordered {0} x{1} -> {2}", {CropLabel(crop), std::to_string(units), ProductLabel(crop)}));
        }
        if (const int crop = result.refusedCrop; crop > 0)
            Note(F("mill.log.refused", "The mill did not take the order for {0}, skipped this run", {CropLabel(crop)}));
        ReadRecipes(r);
        ReadMills(r);
        if (result.outcome == Outcome::NoMill) {
            Halt(T("mill.log.no_mill", "Stopped: no stone mill in the home"));
            return;
        }
        // Nothing to order until the mill finishes: sleep until then (output is collected in one go).
        // A watching list run keeps its interval instead, so newly harvested crops are ordered soon.
        const bool watching = result.outcome == Outcome::Idle && run_.mode == 1 && run_.keepWatching;
        if (const int sleep = std::min(result.sleepSeconds, kLongestSleep); sleep > 0 && !watching)
            nextTick_ = std::max(nextTick_, Clock::now() + std::chrono::seconds(sleep) + 500ms);
        if (result.outcome != Outcome::Idle) return;
        int left = 0, done = 0;
        for (const auto& mill : local_.mills) {
            left += mill.left;
            done += mill.done;
        }
        if (left > 0 || (run_.autoCollect && done > 0)) return;  // the queue is still working
        if (run_.mode == 1) {
            if (!run_.keepWatching) Halt(T("mill.log.done_list", "Finished: nothing left to process"));
            return;
        }
        if (local_.remaining.empty()) Halt(T("mill.log.done_queue", "Finished: every target is done"));
        else if (native_.Refused()) Halt(T("mill.log.short_refused", "Stopped: the remaining targets lack crops or were refused by the mill"));
        else Halt(T("mill.log.short", "Stopped: not enough crops for the remaining targets"));
    }
    void Execute(Runtime& r, const Command& command) {
        switch (command.kind) {
        case Kind::Start:
            Begin(r, command.settings);
            ReadMills(r);
            return;
        case Kind::Stop:
            if (running_) Halt(T("mill.log.stopped", "Stopped"));
            return;
        case Kind::Refresh:
            ReadRecipes(r);
            ReadMills(r);
            return;
        case Kind::Items:
            ReadItems(r);
            return;
        }
    }
    static CabbirdStatusV1 CABBIRD_CALL Work(void* raw, const CabbirdIl2CppApiV2* api) noexcept {
        auto& p = *static_cast<Panel*>(raw);
        try {
            if (!api || api->struct_size < sizeof(*api) || api->api_version != 2) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
            Runtime runtime(*api, &p.metadata_);
            const auto now = Clock::now();
            try {
                native::Require(p.layoutError_.empty(), p.layoutError_);
                // One by one: a failed refresh must not drop a stop queued behind it.
                std::exception_ptr failed;
                for (const auto& command : p.work_)
                    try { p.Execute(runtime, command); } catch (...) { if (!failed) failed = std::current_exception(); }
                if (failed) std::rethrow_exception(failed);
                if (p.running_ && now >= p.nextTick_) {
                    p.nextTick_ = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(p.run_.interval));
                    p.Tick(runtime);
                }
                p.local_.error.clear();
            } catch (const std::exception& error) {
                if (p.local_.error != error.what()) p.Log(error.what());
                p.local_.error = error.what();
                if (p.running_) p.nextTick_ = now + 3s;
            }
            p.work_.clear();
            p.local_.running = p.running_;
            ++p.local_.version;
            return sdk::Ok();
        } catch (...) {
            p.work_.clear();
            return Status(CABBIRD_STATUS_V1_FAILED);
        }
    }

    // ------------------------------------------------------------------------------------------
    // Render domain

    void Send(Kind kind) { outbox_.push_back({kind, settings_}); }
    void Exchange() {
        std::unique_lock guard(lock_, std::try_to_lock);
        if (!guard) return;
        inbox_.insert(inbox_.end(), outbox_.begin(), outbox_.end());
        outbox_.clear();
        if (status_.version != shown_.version) shown_ = status_;
    }
    void Text(const std::string& text) { ui_->text(ui_->user, StringView(text)); }
    void Wrapped(const std::string& text) { ui_->text_wrapped(ui_->user, StringView(text)); }
    void SameLine() { ui_->same_line(ui_->user, 0, -1); }
    bool Button(const std::string& label, bool enabled = true) {
        return ui_->button_enabled(ui_->user, StringView(label), 0, 0, enabled) != 0;
    }
    bool Selected(const std::string& label, bool selected) {
        return ui_->button_selected ? ui_->button_selected(ui_->user, StringView(label), 0, 0, selected, 1) != 0
                                    : ui_->button(ui_->user, StringView((selected ? "> " : "") + label), 0, 0) != 0;
    }
    void Check(const std::string& label, int& value) { ui_->checkbox(ui_->user, StringView(label), &value); }
    void Slider(const std::string& label, float& value, Range2 range) {
        ui_->set_next_item_width(ui_->user, 160);
        ui_->slider_float(ui_->user, StringView(label), &value, range.low, range.high);
        value = std::clamp(value, range.low, range.high);
    }
    bool Column() { return ui_->table_next_column(ui_->user) != 0; }

    std::string TypeName(int type) const {
        switch (type) {
        case 300: return T("mill.type.300", "Wood");
        case 301: return T("mill.type.301", "Stone");
        case 302: return T("mill.type.302", "Material");
        case 303: return T("mill.type.303", "Ore");
        case 305: return T("mill.type.305", "Crop");
        case 306: return T("mill.type.306", "Fruit");
        case 307: return T("mill.type.307", "Herb");
        case 308: return T("mill.type.308", "Meat, egg and milk");
        case 309: return T("mill.type.309", "Fish");
        case 310: return T("mill.type.310", "Seed");
        case 311: return T("mill.type.311", "Particle");
        case 312: return T("mill.type.312", "Card material");
        case 313: return T("mill.type.313", "Leather and cloth");
        case 314: return T("mill.type.314", "Flower");
        case 315: return T("mill.type.315", "Craft");
        case 317: return T("mill.type.317", "Cooking intermediate");
        case 350: return T("mill.type.350", "Industrial intermediate");
        case 351: return T("mill.type.351", "Brick");
        case 353: return T("mill.type.353", "Ingot");
        case 355: return T("mill.type.355", "Dish");
        case 358: return T("mill.type.358", "Golden crop");
        case 360: return T("mill.type.360", "Cooking material");
        default: return F("mill.type.other", "Type {0}", {std::to_string(type)});
        }
    }
    static int Target(const Settings& s, int crop) {
        for (const auto& entry : s.queue)
            if (entry.crop == crop) return entry.units;
        return 0;
    }
    static void SetTarget(Settings& s, int crop, int units) {
        const auto it = std::find_if(s.queue.begin(), s.queue.end(), [&](const QueueEntry& e) { return e.crop == crop; });
        if (units <= 0) {
            if (it != s.queue.end()) s.queue.erase(it);
        } else if (it != s.queue.end()) {
            it->units = units;
        } else if (s.queue.size() < kMaximumEntries) {
            s.queue.push_back({crop, units});
        }
    }
    static int Possible(const Settings& s, const Recipe& recipe, const Crop& crop) {
        return recipe.per > 0 ? std::max(0, (crop.have - s.reserve) / recipe.per) : 0;
    }

    void DrawHeader() {
        auto& s = settings_;
        const bool running = shown_.running;
        if (running) {
            if (Button(T("mill.action.stop", "Stop"))) Send(Kind::Stop);
        } else if (Button(T("mill.action.start", "Start"), !shown_.recipes.empty())) {
            Send(Kind::Start);
        }
        if (running) {
            SameLine();
            Text(F("mill.status.running", "Running, {0} ordered, collected {1} times",
                   {std::to_string(shown_.ordered), std::to_string(shown_.collects)}));
        }
        if (shown_.noMill) Text(T("mill.status.no_mill", "No stone mill in the home"));
        for (const auto& mill : shown_.mills)
            Text(F("mill.status.mill", "Mill queue {0}/{1}, {2} in production, {3} ready",
                   {std::to_string(mill.queued), std::to_string(mill.max), std::to_string(mill.left), std::to_string(mill.done)}));
        if (!shown_.error.empty()) Wrapped(F("mill.status.error", "Error: {0}", {shown_.error}));
        if (running) return;  // the run keeps the settings it started with

        if (Selected(T("mill.mode.queue", "Manual targets"), s.mode == 0)) s.mode = 0;
        SameLine();
        if (Selected(T("mill.mode.list", "Black/white list"), s.mode == 1)) s.mode = 1;
        if (s.mode == 1) {
            if (Selected(T("mill.list.black", "Blacklist: skip listed crops"), s.listMode == 0)) s.listMode = 0;
            SameLine();
            if (Selected(T("mill.list.white", "Whitelist: only listed crops"), s.listMode == 1)) s.listMode = 1;
        }
    }
    void DrawRecipes() {
        auto& s = settings_;
        const bool editable = !shown_.running;
        if (shown_.recipes.empty()) return;
        if (editable) {
            if (s.mode == 0) {
                if (Button(T("mill.action.fill", "Fill from stock"))) {
                    for (const auto& recipe : shown_.recipes)
                        if (!recipe.locked)
                            for (const auto& crop : recipe.crops) SetTarget(s, crop.crop, Possible(s, recipe, crop));
                }
                SameLine();
                if (Button(T("mill.action.clear_targets", "Clear targets"))) s.queue.clear();
            } else if (Button(T("mill.action.clear_list", "Clear list"))) {
                s.listed.clear();
            }
        }
        const bool manual = s.mode == 0;
        const int columns = manual ? 5 : 4;
        if (!ui_->begin_table(ui_->user, StringView("mill-recipes"), columns, CABBIRD_UI_TABLE_V1_SIZING_STRETCH_PROP, 0, 0))
            return;
        ui_->table_next_row(ui_->user);
        if (Column()) Text(T("mill.col.crop", "Crop -> product"));
        if (Column()) Text(T("mill.col.stock", "Stock"));
        if (Column()) Text(T("mill.col.possible", "Possible"));
        if (Column()) Text(manual ? T("mill.col.target", "Target") : T("mill.col.listed", "Listed"));
        if (manual && Column()) Text(T("mill.col.left", "Left"));
        for (const auto& recipe : shown_.recipes) {
            for (const auto& crop : recipe.crops) {
                ui_->table_next_row(ui_->user);
                if (Column()) Text(Label(crop.crop, crop.cropName) + " -> " + Label(crop.out, crop.outName));
                if (Column()) Text(std::to_string(crop.have));
                if (Column()) Text(std::to_string(Possible(s, recipe, crop)));
                if (Column()) {
                    const std::string id = "##mill-" + std::to_string(crop.crop);
                    if (recipe.locked) {
                        Text(T("mill.locked", "Locked"));
                    } else if (!editable) {
                        Text(manual ? std::to_string(Target(s, crop.crop))
                                    : (Listed(s, crop.crop) ? T("mill.yes", "Yes") : std::string{"-"}));
                    } else if (manual) {
                        std::uint32_t units = static_cast<std::uint32_t>(Target(s, crop.crop));
                        ui_->set_next_item_width(ui_->user, -1);
                        if (ui_->input_uint32(ui_->user, StringView(id), &units, 1, 10))
                            SetTarget(s, crop.crop, static_cast<int>(std::min<std::uint32_t>(units, kMaximumUnits)));
                    } else {
                        int value = Listed(s, crop.crop) ? 1 : 0;
                        if (ui_->checkbox(ui_->user, StringView(id), &value)) {
                            if (value && !Listed(s, crop.crop) && s.listed.size() < kMaximumEntries) s.listed.push_back(crop.crop);
                            if (!value) std::erase(s.listed, crop.crop);
                        }
                    }
                }
                if (manual && Column()) {
                    const auto it = shown_.remaining.find(crop.crop);
                    Text(shown_.running && it != shown_.remaining.end() ? std::to_string(it->second) : std::string{"-"});
                }
            }
        }
        ui_->end_table(ui_->user);
    }
    void DrawOptions() {
        auto& s = settings_;
        std::uint32_t reserve = static_cast<std::uint32_t>(s.reserve);
        ui_->set_next_item_width(ui_->user, 160);
        if (ui_->input_uint32(ui_->user, StringView(T("mill.option.reserve", "Keep of each crop")), &reserve, 1, 10))
            s.reserve = static_cast<int>(std::min<std::uint32_t>(reserve, kMaximumReserve));
        Check(T("mill.option.collect", "Collect finished products"), s.autoCollect);
        if (s.mode == 1) Check(T("mill.option.watch", "Keep running for new harvests"), s.keepWatching);
        Slider(T("mill.option.interval", "Check interval (s)"), s.interval, kInterval);
        Slider(T("mill.option.confirm", "Order confirm wait (s)"), s.confirmWait, kConfirmWait);
    }
    void DrawItems() {
        itemsTab_ = true;
        if (Button(T("mill.action.refresh", "Refresh"))) {
            Send(Kind::Items);
            nextItems_ = Clock::now() + 5s;
        }
        SameLine();
        ui_->set_next_item_width(ui_->user, -1);
        ui_->input_text(ui_->user, StringView("##mill-filter"), filter_.data(), filter_.size(), 0);
        const std::string_view filter(filter_.data());
        if (!ui_->begin_child(ui_->user, StringView("mill-items"), 0, 0, 0)) {
            ui_->end_child(ui_->user);
            return;
        }
        if (ui_->begin_table(ui_->user, StringView("mill-item-table"), 4, CABBIRD_UI_TABLE_V1_SIZING_STRETCH_PROP, 0, 0)) {
            ui_->table_next_row(ui_->user);
            if (Column()) Text(T("mill.col.id", "ID"));
            if (Column()) Text(T("mill.col.name", "Name"));
            if (Column()) Text(T("mill.col.type", "Type"));
            if (Column()) Text(T("mill.col.count", "Count"));
            for (const auto& item : shown_.items) {
                const auto id = std::to_string(item.id);
                const auto name = Label(item.id, item.name);
                const auto type = TypeName(item.type);
                if (!filter.empty() && !ui_->filter_match(ui_->user, StringView(filter), StringView(id + " " + name + " " + type)))
                    continue;
                ui_->table_next_row(ui_->user);
                if (Column()) Text(id);
                if (Column()) Text(name);
                if (Column()) Text(type);
                if (Column()) Text(std::to_string(item.count));
            }
            ui_->end_table(ui_->user);
        }
        ui_->end_child(ui_->user);
    }
    void DrawLog() {
        if (!ui_->begin_child(ui_->user, StringView("mill-log"), 0, 0, 0)) {
            ui_->end_child(ui_->user);
            return;
        }
        for (auto it = shown_.log.rbegin(); it != shown_.log.rend(); ++it) Wrapped(*it);
        ui_->end_child(ui_->user);
    }
    void DrawContent() {
        const auto now = Clock::now();
        if (now >= nextRefresh_) {
            nextRefresh_ = now + 3s;
            Send(Kind::Refresh);
        }
        if (itemsTab_ && now >= nextItems_) {
            nextItems_ = now + 5s;
            Send(Kind::Items);
        }
        itemsTab_ = false;
        DrawHeader();
        ui_->separator(ui_->user);
        if (!ui_->begin_tab_bar(ui_->user, StringView("mill-tabs"), 0)) return;
        const auto tab = [&](const std::string& label, auto&& body) {
            if (ui_->begin_tab_item(ui_->user, StringView(label), nullptr, 0, 1)) {
                body();
                ui_->end_tab_item(ui_->user);
            }
        };
        tab(T("mill.tab.recipes", "Recipes"), [&] { DrawRecipes(); });
        tab(T("mill.tab.options", "Options"), [&] { DrawOptions(); });
        tab(T("mill.tab.items", "Home items"), [&] { DrawItems(); });
        tab(T("mill.tab.log", "Log"), [&] { DrawLog(); });
        ui_->end_tab_bar(ui_->user);
    }

    const Localizer* text_{};
    const CabbirdCoreServiceV1* core_{};
    const CabbirdUiServiceV1* ui_{};
    ConfigStore config_;
    Layout layout_;  // from the package Profile, immutable after Bind
    std::string layoutError_;

    // Render-owned.
    Settings settings_;
    std::array<char, kFilterCapacity> filter_{};
    std::vector<Command> outbox_;
    Shared shown_;
    Clock::time_point nextRefresh_{}, nextItems_{};
    bool itemsTab_{};

    // Shared; render only try_locks.
    std::mutex lock_;
    std::vector<Command> inbox_;
    Shared status_;

    // Game-owned.
    native::Cache metadata_;
    State native_;
    std::vector<Command> work_;
    Shared local_;
    Settings run_;
    bool running_{};
    Clock::time_point nextTick_{};
};
} // namespace cabbird::plugins::mill
