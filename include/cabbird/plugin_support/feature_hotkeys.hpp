#pragma once

#include "cabbird/plugin_support/spatial.hpp"
#include <functional>
#include <limits>
#include <utility>

namespace cabbird::plugins {

// Built-in plugin helper, not a DLL ABI. Bind in Load, Draw in Render, Update
// and ReleaseHolds in Game, then Stop in Lifecycle after Game cleanup drains.
// get returns the owner's desired setting. set(value, true) changes only its
// temporary effective override; it must not change desired or enqueue settings.
// set(value, false) is an ordinary persistent user edit. Callback bodies may
// acquire the owner's lock: no callback runs while the helper mutex is held.
// Every Game frame, first copy desired into effective, call Update before any
// feature throttling, then apply effective. Held toggles are reasserted even
// when multiple Game callbacks observe the same Render input sequence.
class FeatureHotkeys final {
public:
    enum class Mode : std::uint32_t { Press, Hold };
    struct Binding {
        std::uint32_t virtual_key{}, modifiers{};
        Mode mode{Mode::Press};
        bool operator==(const Binding&) const = default;
    };
    struct Entry {
        std::string id, label_key, english;
        std::function<bool()> get;
        std::function<void(bool value, bool transient)> set;
        std::function<void()> action;
        Binding defaults{};
    };
    // Existing plugin settings may seed defaults only when the key is
    // supported; an unsupported legacy key can then become unbound locally.
    static bool ValidBinding(Binding value, bool toggle) {
        return Valid(value, toggle);
    }

    CabbirdStatusV1 Bind(const CabbirdHostApiV1* host, sdk::Localizer& text, std::vector<Entry> entries) {
        if (bound_ || entries.empty() || entries.size() > 256) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
        text_ = &text;
        const auto input = sdk::Host(host).Query<CabbirdInputServiceV1>(CABBIRD_INPUT_SERVICE_V1_ID);
        input_ = input && input->struct_size >= sizeof(*input.get()) ? input.get() : nullptr;
        core_ = Query<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        if (!input_ || !input_->snapshot || !input_->was_pressed || !input_->register_hotkey || !input_->release_hotkey)
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        rows_.reserve(entries.size());
        for (auto& entry : entries) {
            const bool toggle = bool(entry.get) && bool(entry.set) && !entry.action;
            if (!ValidId(entry.id) || entry.label_key.empty() || entry.english.empty() ||
                (!toggle && (!entry.action || entry.get || entry.set)) || !Valid(entry.defaults, toggle) ||
                std::any_of(rows_.begin(), rows_.end(), [&](const Row& r) { return r.entry.id == entry.id; }))
                return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
            const auto binding = entry.defaults;
            rows_.push_back({std::move(entry), binding});
        }
        const auto item_schema = ObjectSchema({{"id", {{"type", "string"}, {"minLength", 1}, {"maxLength", 96}}},
            {"key", {{"type", "integer"}, {"minimum", 0}, {"maximum", 254}}},
            {"modifiers", {{"type", "integer"}, {"minimum", 0}, {"maximum", 15}}},
            {"mode", {{"type", "integer"}, {"minimum", 0}, {"maximum", 1}}}});
        const auto status = config_.Bind(host, "feature-hotkeys", ObjectSchema({
            {"bindings", {{"type", "array"}, {"maxItems", 256}, {"items", item_schema}}}}));
        if (!Succeeded(status)) return status;
        try {
            if (const auto saved = config_.Read()) {
                auto bindings = Bindings();
                for (const auto& item : saved->at("bindings")) {
                    const auto id = item.at("id").get<std::string>();
                    const Binding value{item.at("key").get<std::uint32_t>(), item.at("modifiers").get<std::uint32_t>(),
                        static_cast<Mode>(item.at("mode").get<std::uint32_t>())};
                    for (std::size_t i{}; i < rows_.size(); ++i) if (rows_[i].entry.id == id) {
                        if (!Valid(value, bool(rows_[i].entry.get))) throw std::runtime_error("Invalid feature hotkey binding");
                        bindings[i] = value;
                    }
                }
                for (std::size_t i{}; i < rows_.size(); ++i) rows_[i].binding = bindings[i];
            }
        } catch (...) { Log("Invalid saved feature hotkeys; using defaults"); }
        for (std::size_t i{}; i < rows_.size(); ++i) { rows_[i].owner = this; rows_[i].index = i; }
        bound_ = true;
        return sdk::Ok();
    }

    std::optional<Binding> GetBinding(std::string_view id) const {
        std::scoped_lock lock(mutex_);
        for (const auto& row : rows_) if (row.entry.id == id) return row.binding;
        return {};
    }
    bool SetBinding(std::string_view id, Binding value) {
        std::scoped_lock lock(mutex_);
        if (!bound_ || stopped_) return false;
        for (auto& row : rows_) if (row.entry.id == id) {
            if (!Valid(value, bool(row.entry.get))) return false;
            if (row.binding != value) { row.binding = value; dirty_ = true; PersistLocked(); }
            return true;
        }
        return false;
    }
    void CancelCapture() {
        std::scoped_lock lock(mutex_); CancelCaptureLocked();
    }

    // V1 registered callbacks retain taps between Game updates and enqueue
    // only intents. Snapshots release and reassert temporary Game holds.
    bool Update() noexcept {
        try {
            std::vector<Binding> bindings;
            std::vector<CabbirdGenerationHandleV1> handles;
            std::vector<Pending> pending;
            bool recording{};
            std::optional<std::uint64_t> suppressed;
            { std::scoped_lock lock(mutex_);
              if (!bound_ || stopped_) return true;
              RefreshBindingsLocked(); bindings = Bindings();
              for (const auto& row : rows_) handles.push_back(row.registered && !row.registration_failed && row.registered_binding == row.binding
                  ? row.hotkey : CabbirdGenerationHandleV1{});
              pending = std::exchange(pending_, {}); recording = recording_ != kNone; suppressed = suppress_sequence_; }
            CabbirdInputSnapshotV1 sample{sizeof(sample)};
            if (!Succeeded(input_->snapshot(input_->user, &sample))) { sampled_ = false; CancelCapture(); return ReleaseHolds(); }
            bool fresh = sampled_ && sample.sequence != last_sequence_;
            std::array<bool, 256> pressed{}, needed{};
            if (fresh && !recording) {
                for (std::size_t i{}; i < bindings.size(); ++i) if (handles[i].id && bindings[i].virtual_key) {
                    needed[bindings[i].virtual_key] = true;
                    for (const auto key : {0x10u, 0x11u, 0x12u, 0x5bu, 0x5cu}) needed[key] = true;
                }
                for (std::uint32_t key = 1; key <= 254; ++key) if (needed[key]) pressed[key] = Pressed(key);
                CabbirdInputSnapshotV1 confirmed{sizeof(confirmed)};
                if (!Succeeded(input_->snapshot(input_->user, &confirmed))) { sampled_ = false; CancelCapture(); return ReleaseHolds(); }
                if (confirmed.sequence != sample.sequence) { fresh = false; pressed.fill(false); }
                sample = confirmed;
            }
            // V1 has no OS-focus or hidden flag. A recording whose observed
            // modal keyboard capture disappeared is cancelled; callers also
            // cancel explicitly when their window closes or Draw is hidden.
            if (recording) {
                std::scoped_lock lock(mutex_);
                if (sample.capture_flags & (CABBIRD_INPUT_CAPTURE_V1_KEYBOARD | CABBIRD_INPUT_CAPTURE_V1_TEXT)) recording_capture_seen_ = true;
                else if (recording_capture_seen_) CancelCaptureLocked();
            }
            const bool blocked = recording || (suppressed && *suppressed == sample.sequence);
            bool success = true;
            for (std::size_t i{}; i < rows_.size(); ++i) {
                auto& row = rows_[i];
                const auto binding = bindings[i];
                const auto capture_mask = binding.virtual_key >= 4 && binding.virtual_key <= 6
                    ? CABBIRD_INPUT_CAPTURE_V1_MOUSE : (CABBIRD_INPUT_CAPTURE_V1_KEYBOARD | CABBIRD_INPUT_CAPTURE_V1_TEXT);
                const bool captured = blocked || (sample.capture_flags & capture_mask);
                const bool rebound = !row.initialized || row.applied_binding != binding;
                const bool down = binding.virtual_key && Down(sample, binding.virtual_key) && sample.modifiers == binding.modifiers;
                // Ordinary presses have exactly one source: the registered
                // callback. Poll only a modifier pressed after the main key;
                // that chord transition has no registered main-key callback.
                const bool edge = fresh && !rebound && !captured && handles[i].id && !row.down && down &&
                    !pressed[binding.virtual_key] && ModifierPressed(pressed, binding.modifiers);
                row.applied_binding = binding; row.initialized = true; row.down = down;
                try {
                    if (row.held && (captured || rebound || !down)) Restore(row);
                    const auto invoke = [&](std::uint64_t sequence, bool native) {
                        if (native) {
                            if (row.last_press && sequence <= *row.last_press) return;
                            row.last_press = sequence;
                        }
                        if (captured || rebound) return;
                        if (row.entry.action) row.entry.action();
                        else if (binding.mode == Mode::Hold) { if (down) { row.held = true; row.entry.set(true, true); } }
                        else row.entry.set(!row.entry.get(), false);
                    };
                    for (const auto& event : pending) if (event.index == i && event.handle.id == handles[i].id &&
                        event.handle.generation == handles[i].generation) {
                        if (suppressed && *suppressed == event.sequence) continue;
                        invoke(event.sequence, true);
                    }
                    if (edge) invoke(sample.sequence, false);
                    if (row.held) row.entry.set(true, true);
                } catch (...) { success = false; Log("Feature hotkey callback failed"); }
            }
            sampled_ = true; last_sequence_ = sample.sequence;
            return success;
        } catch (...) { Log("Feature hotkey update failed"); return false; }
    }

    bool ReleaseHolds() noexcept {
        bool success = true;
        for (auto& row : rows_) if (row.held) {
            try { Restore(row); } catch (...) { success = false; Log("Feature hotkey hold could not be restored"); }
        }
        return success;
    }

    // No Game callback is invoked from Lifecycle. A failed hold restoration
    // keeps Stop unsuccessful so the owner can retain its existing generation.
    bool Stop() noexcept {
        try {
            bool queued{}, released = true;
            { std::scoped_lock lock(mutex_); stopped_ = true; CancelCaptureLocked(); pending_.clear(); queued = PersistLocked();
              for (auto& row : rows_) released = ReleaseBindingLocked(row) && released; }
            const bool saved = config_.Stop();
            return queued && saved && released && std::none_of(rows_.begin(), rows_.end(), [](const Row& r) { return r.held; });
        } catch (...) { return false; }
    }

    template<class DrawFeatures>
    void DrawTabbed(const CabbirdUiServiceV1* ui, std::string_view feature_title, DrawFeatures&& draw_features) {
        DrawTabbed(ui, feature_title, std::forward<DrawFeatures>(draw_features), {}, [] {});
    }

    // extra_title names one more tab drawn between the features and the hotkeys; empty draws none.
    template<class DrawFeatures, class DrawExtra>
    void DrawTabbed(const CabbirdUiServiceV1* ui, std::string_view feature_title, DrawFeatures&& draw_features,
                    std::string_view extra_title, DrawExtra&& draw_extra) {
        bool drawn{};
        struct Capture {
            FeatureHotkeys& owner; bool& drawn;
            ~Capture() { if (!drawn) owner.CancelCapture(); }
        } capture{*this, drawn};
        if (!text_ || !ui || ui->struct_size < sizeof(*ui) || !ui->begin_tab_bar || !ui->end_tab_bar ||
            !ui->begin_tab_item || !ui->end_tab_item) return;
        if (!ui->begin_tab_bar(ui->user, StringView("feature-hotkeys.tabs"), 0)) return;
        struct EndBar { const CabbirdUiServiceV1* ui; ~EndBar() { ui->end_tab_bar(ui->user); } } bar{ui};
        const auto features = std::string(feature_title) + "###feature-hotkeys.features";
        if (ui->begin_tab_item(ui->user, StringView(features), nullptr, 0, 1)) {
            struct EndItem { const CabbirdUiServiceV1* ui; ~EndItem() { ui->end_tab_item(ui->user); } } item{ui};
            draw_features();
        }
        if (!extra_title.empty()) {
            const auto extra = std::string(extra_title) + "###feature-hotkeys.extra";
            if (ui->begin_tab_item(ui->user, StringView(extra), nullptr, 0, 1)) {
                struct EndItem { const CabbirdUiServiceV1* ui; ~EndItem() { ui->end_tab_item(ui->user); } } item{ui};
                draw_extra();
            }
        }
        if (ui->begin_tab_item(ui->user, StringView(text_->Label("hotkeys.title", "Hotkeys", "feature-hotkeys.bindings")), nullptr, 0, 1)) {
            struct EndItem { const CabbirdUiServiceV1* ui; ~EndItem() { ui->end_tab_item(ui->user); } } item{ui};
            drawn = true;
            Draw(ui, false);
        }
    }

    void Draw(const CabbirdUiServiceV1* ui, bool show_title = true) {
        if (!text_ || !ui || ui->struct_size < sizeof(*ui) || !ui->text || !ui->button || !ui->checkbox || !ui->same_line ||
            !ui->open_popup || !ui->begin_popup_modal || !ui->end_popup || !ui->close_current_popup) return;
        std::scoped_lock lock(mutex_);
        if (!bound_ || stopped_) return;
        if (show_title) ui->text(ui->user, StringView(text_->Text("hotkeys.title", "Hotkeys")));
        for (std::size_t i{}; i < rows_.size(); ++i) {
            auto& row = rows_[i]; auto binding = row.binding;
            ui->text(ui->user, StringView(text_->Text(row.entry.label_key, row.entry.english)));
            const auto key = recording_ == i ? text_->Text("hotkeys.listening", "Press a key") : BindingName(binding);
            if (ui->button(ui->user, StringView(key + "###hotkey-bind-" + row.entry.id), 0, 0)) {
                if (recording_ == i) CancelCaptureLocked();
                else {
                    CabbirdInputSnapshotV1 sample{sizeof(sample)};
                    if (Succeeded(input_->snapshot(input_->user, &sample))) {
                        recording_sequence_ = sample.sequence; recording_ = i; recording_capture_seen_ = false;
                        suppress_sequence_ = sample.sequence; popup_open_ = true; popup_close_ = false;
                    }
                }
            }
            ui->same_line(ui->user, 0, -1);
            if (ui->button(ui->user, StringView(text_->Label("hotkeys.clear", "Clear", "hotkey-clear-" + row.entry.id)), 0, 0)) {
                binding.virtual_key = 0; binding.modifiers = 0;
                if (recording_ == i) CancelCaptureLocked();
            }
            if (row.entry.get) {
                ui->same_line(ui->user, 0, -1); int hold = binding.mode == Mode::Hold;
                const auto checkbox = ui->checkbox_square ? ui->checkbox_square : ui->checkbox;
                if (checkbox(ui->user, StringView(text_->Label("hotkeys.hold", "Hold", "hotkey-mode-" + row.entry.id)), &hold))
                    binding.mode = hold ? Mode::Hold : Mode::Press;
            }
            if (row.binding != binding) { row.binding = binding; dirty_ = true; }
            if (row.registration_failed) ui->text(ui->user, StringView(text_->Text("hotkeys.unavailable", "Choose another hotkey binding")));
        }
        DrawCaptureLocked(ui);
        PersistLocked();
    }

private:
    struct Row {
        Entry entry;
        Binding binding, applied_binding;
        bool initialized{}, down{}, held{};
        FeatureHotkeys* owner{};
        std::size_t index{};
        CabbirdGenerationHandleV1 hotkey{};
        Binding registered_binding;
        bool registered{}, registration_failed{};
        std::optional<std::uint64_t> last_press;
    };
    struct Pending { std::size_t index; CabbirdGenerationHandleV1 handle; std::uint64_t sequence; };
    static constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
    static bool ValidId(std::string_view value) {
        return !value.empty() && value.size() <= 96 && std::all_of(value.begin(), value.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        });
    }
    static bool Modifier(std::uint32_t key) {
        return key == 0x10 || key == 0x11 || key == 0x12 || key == 0x5b || key == 0x5c ||
            (key >= 0xa0 && key <= 0xa5) || key == 0x14 || key == 0x90 || key == 0x91;
    }
    static bool Valid(Binding b, bool toggle) {
        return b.virtual_key <= 254 && b.virtual_key != 1 && b.virtual_key != 2 && b.virtual_key != 3 && b.virtual_key != 7 &&
            b.virtual_key != 8 && b.virtual_key != 0x1b && b.virtual_key != 0x2e && !Modifier(b.virtual_key) &&
            !(b.modifiers & ~15u) && (b.mode == Mode::Press || (toggle && b.mode == Mode::Hold));
    }
    static bool Down(const CabbirdInputSnapshotV1& s, std::uint32_t key) {
        if (key == 4) return (s.mouse_buttons & (1u << 2)) != 0;
        if (key == 5 || key == 6) return (s.mouse_buttons & (1u << (key - 2))) != 0;
        return (s.keys[key / 8] & (1u << (key % 8))) != 0;
    }
    bool Pressed(std::uint32_t key) const {
        int pressed{}; return Succeeded(input_->was_pressed(input_->user, key, &pressed)) && pressed;
    }
    static bool ModifierPressed(const std::array<bool, 256>& pressed, std::uint32_t modifiers) {
        return ((modifiers & CABBIRD_INPUT_MODIFIER_V1_SHIFT) && pressed[0x10]) ||
            ((modifiers & CABBIRD_INPUT_MODIFIER_V1_CONTROL) && pressed[0x11]) ||
            ((modifiers & CABBIRD_INPUT_MODIFIER_V1_ALT) && pressed[0x12]) ||
            ((modifiers & CABBIRD_INPUT_MODIFIER_V1_SUPER) && (pressed[0x5b] || pressed[0x5c]));
    }
    static void CABBIRD_CALL OnPressed(void* raw, CabbirdGenerationHandleV1 handle, const CabbirdInputSnapshotV1* sample) noexcept {
        auto& row = *static_cast<Row*>(raw); auto& owner = *row.owner;
        try {
            std::scoped_lock lock(owner.mutex_);
            if (!sample || !owner.bound_ || owner.stopped_ || owner.recording_ != kNone ||
                row.hotkey.id != handle.id || row.hotkey.generation != handle.generation) return;
            owner.pending_.push_back({row.index, handle, sample->sequence});
        } catch (...) { owner.Log("Feature hotkey press could not be queued"); }
    }
    bool ReleaseBindingLocked(Row& row) {
        if (!row.hotkey.id) return true;
        const auto status = input_->release_hotkey(input_->user, row.hotkey);
        if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_NOT_FOUND) return false;
        row.hotkey = {}; return true;
    }
    void RefreshBindingsLocked() {
        for (auto& row : rows_) {
            if (row.registered && row.registered_binding == row.binding) continue;
            if (!ReleaseBindingLocked(row)) { row.registration_failed = true; continue; }
            row.registered = true; row.registered_binding = row.binding; row.registration_failed = false;
            if (!row.binding.virtual_key) continue;
            const auto id = std::string("feature-hotkeys.") + row.entry.id;
            CabbirdHotkeySpecV1 spec{sizeof(spec), row.binding.modifiers, row.binding.virtual_key, 0, StringView(id)};
            const auto status = input_->register_hotkey(input_->user, &spec, OnPressed, &row, &row.hotkey);
            if (!Succeeded(status)) { row.registration_failed = true; row.hotkey = {}; Log("Feature hotkey registration is unavailable or conflicts with another binding"); }
        }
    }
    static void Restore(Row& row) { row.entry.set(row.entry.get(), true); row.held = false; }
    std::vector<Binding> Bindings() const {
        std::vector<Binding> result; result.reserve(rows_.size());
        for (const auto& row : rows_) result.push_back(row.binding);
        return result;
    }
    bool PersistLocked() {
        if (!dirty_) return true;
        Json values = Json::array();
        for (const auto& row : rows_) values.push_back({{"id", row.entry.id}, {"key", row.binding.virtual_key},
            {"modifiers", row.binding.modifiers}, {"mode", static_cast<std::uint32_t>(row.binding.mode)}});
        if (!config_.Queue({{"bindings", std::move(values)}})) return false;
        dirty_ = false; return true;
    }
    void CancelCaptureLocked() {
        if (recording_ != kNone) popup_close_ = true;
        recording_ = kNone; popup_open_ = false;
    }
    void DrawCaptureLocked(const CabbirdUiServiceV1* ui) {
        if (recording_ == kNone && !popup_close_) return;
        const auto title = text_->Label("hotkeys.listening", "Press a key", "feature-hotkeys-recording");
        if (popup_open_) { ui->open_popup(ui->user, StringView(title)); popup_open_ = false; }
        int open = 1;
        if (ui->begin_popup_modal(ui->user, StringView(title), &open, 0)) {
            struct End { const CabbirdUiServiceV1* ui; ~End() { ui->end_popup(ui->user); } } end{ui};
            if (recording_ != kNone) {
                const auto& entry = rows_[recording_].entry;
                ui->text(ui->user, StringView(text_->Text(entry.label_key, entry.english)));
                CaptureLocked();
            }
            if (popup_close_ || recording_ == kNone) { ui->close_current_popup(ui->user); popup_close_ = false; }
        } else if (recording_ == kNone) popup_close_ = false;
        if (!open) CancelCaptureLocked();
    }
    void CaptureLocked() {
        if (recording_ == kNone) return;
        CabbirdInputSnapshotV1 sample{sizeof(sample)};
        if (!Succeeded(input_->snapshot(input_->user, &sample))) return;
        if (sample.sequence == recording_sequence_) return;
        for (std::uint32_t key = 4; key <= 254; ++key) {
            if (key == 7 || Modifier(key) || !Pressed(key)) continue;
            CabbirdInputSnapshotV1 confirmed{sizeof(confirmed)};
            if (!Succeeded(input_->snapshot(input_->user, &confirmed)) || confirmed.sequence != sample.sequence) return;
            suppress_sequence_ = sample.sequence;
            if (key == 0x1b) { CancelCaptureLocked(); return; }
            auto& value = rows_[recording_].binding;
            const auto vk = key == 8 || key == 0x2e ? 0u : key;
            const Binding captured{vk, vk ? sample.modifiers : 0u, value.mode};
            if (Valid(captured, bool(rows_[recording_].entry.get))) { value = captured; dirty_ = true; CancelCaptureLocked(); }
            return;
        }
        recording_sequence_ = sample.sequence;
    }
    std::string BindingName(Binding binding) const {
        if (!binding.virtual_key) return KeyName(0);
        std::string name;
        const auto modifier = [&](std::uint32_t mask, const char* key, const char* fallback) {
            if (binding.modifiers & mask) name += text_->Text(key, fallback) + " + ";
        };
        modifier(CABBIRD_INPUT_MODIFIER_V1_CONTROL, "hotkeys.control", "Ctrl");
        modifier(CABBIRD_INPUT_MODIFIER_V1_SHIFT, "hotkeys.shift", "Shift");
        modifier(CABBIRD_INPUT_MODIFIER_V1_ALT, "hotkeys.alt", "Alt");
        modifier(CABBIRD_INPUT_MODIFIER_V1_SUPER, "hotkeys.super", "Win");
        return name + KeyName(binding.virtual_key);
    }
    std::string KeyName(std::uint32_t key) const {
        if (!key) return text_->Text("hotkeys.unbound", "Unbound");
        if (key == 4 || key == 5 || key == 6) {
            const auto number = std::to_string(key - 1); const std::string_view args[]{number};
            return text_->Format("hotkeys.mouse", "Mouse {0}", args);
        }
        if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z')) return std::string(1, static_cast<char>(key)); // Public key identifiers
        if (key >= 0x70 && key <= 0x87) return "F" + std::to_string(key - 0x70 + 1); // Function-key identifiers
        const auto number = std::to_string(key); const std::string_view args[]{number};
        return text_->Format("hotkeys.key-code", "Key {0}", args);
    }
    void Log(std::string_view message) const noexcept {
        try { if (core_ && core_->log) core_->log(core_->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, StringView(message)); } catch (...) {}
    }
    sdk::Localizer* text_{};
    const CabbirdInputServiceV1* input_{};
    const CabbirdCoreServiceV1* core_{};
    ConfigStore config_;
    mutable std::mutex mutex_;
    std::vector<Row> rows_;
    std::vector<Pending> pending_;
    std::size_t recording_{kNone};
    std::uint64_t last_sequence_{}, recording_sequence_{};
    std::optional<std::uint64_t> suppress_sequence_;
    bool sampled_{}, bound_{}, stopped_{}, dirty_{}, popup_open_{}, popup_close_{}, recording_capture_seen_{};
};
} // namespace cabbird::plugins
