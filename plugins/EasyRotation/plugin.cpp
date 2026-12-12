// Easy Rotation: makes Faranta's normal attacks always chain into her follow-up. When a click asks
// for the next normal attack after her Attack-slot skill or a follow-up hit, the next follow-up hit
// is queued instead. Developer mode adds a log of every skill-state transition.
// Game work lives in the game's own Lua VM (assets/easy_rotation.lua, installed through LuaBridge);
// this file owns settings, the window and log forwarding. Lua is only entered inside with_runtime.
#include "cabbird/plugin_support/lua.hpp"
#include "cabbird/plugin_support/automation.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace {
using namespace cabbird::sdk;
using namespace cabbird::plugins;
using cabbird::plugins::automation::WindowFrame;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaximumModule = 256 * 1024;
constexpr auto kInstallRetry = std::chrono::seconds(5);

// Game data IDs, matched against the hero config ID and skill IDs the game reports at runtime.
// Faranta (hero 111001): her follow-up skill 11100105 has three hits, indexes 0 to 2.
struct FollowUp { std::int32_t hero, skill, hits; };
constexpr FollowUp kFaranta{111001, 11100105, 3};

struct Settings { bool faranta{}, logging{}; };

struct Context {
    explicit Context(const CabbirdHostApiV1* host) : text(host) {}
    Localizer text;
    ConfigStore config;
    const CabbirdCoreServiceV1* core{};
    const CabbirdIl2CppServiceV1* il2cpp{};
    const CabbirdWindowServiceV1* windows{};
    CabbirdGenerationHandleV1 window{};
    std::string module;                 // read once in Load, immutable afterwards
    LuaBridge lua;                      // Game-owned
    bool installed{};                   // Game-owned
    bool ticked{};                      // Game-owned: the module was ticked on the last update
    Clock::time_point retryInstall{};   // Game-owned
    std::string lastFailure;            // Game-owned, suppresses repeated identical warnings
    std::atomic_bool running{};
    std::atomic_bool developer{};       // published by Draw; logging runs only in developer mode
    std::atomic_bool failed{};          // the Lua module could not be installed or ticked
    std::mutex mutex;                   // guards settings
    Settings settings;
};

void Log(Context& c, std::uint32_t level, std::string_view message) noexcept {
    try {
        if (c.core && c.core->log)
            c.core->log(c.core->user, level, StringView(std::string("EasyRotation: ").append(message)));
    } catch (...) {}
}

// fresh: the module was not ticked on the last update, so it drops the state it remembers.
std::string TickChunk(bool enabled, bool logging, bool fresh) {
    std::string chunk = "local m = rawget(_G, \"CabbirdEasyRotation\") if not m then return \"missing\" end return m.tick(";
    chunk += enabled ? "true," : "false,";
    chunk += logging ? "true,{" : "false,{";
    if (enabled) {
        const auto skill = std::to_string(kFaranta.skill);
        chunk += "[" + std::to_string(kFaranta.hero) + "]={entry={" + skill + ",0},";
        for (std::int32_t hit = 0; hit < kFaranta.hits; ++hit)
            chunk += "[\"" + skill + "#" + std::to_string(hit) + "\"]=true,";
        chunk += "},";
    }
    return chunk + (fresh ? "},true)" : "},false)");
}

void Fail(Context& c, std::string message, bool visible) {
    if (message != c.lastFailure) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, message);
    c.lastFailure = std::move(message);
    if (visible) c.failed.store(true);
}

struct Tick { Context& context; bool enabled, logging; };

CabbirdStatusV1 CABBIRD_CALL GameWork(void* raw, const CabbirdIl2CppApiV1* api) noexcept {
    auto& tick = *static_cast<Tick*>(raw);
    auto& c = tick.context;
    try {
        if (!api || api->struct_size < sizeof(*api) || api->api_version != 1) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        const LuaRuntime runtime(*api);
        std::string error;
        std::vector<std::string> values;
        if (!c.lua.Bind(runtime, error) || !c.lua.Started(runtime, error)) {
            Fail(c, error.empty() ? "the game Lua VM has not started" : error, false);
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        }
        const bool fresh = !c.ticked;
        c.ticked = false;
        const auto now = Clock::now();
        if (!c.installed) {
            if (now < c.retryInstall) return Ok();
            c.retryInstall = now + kInstallRetry;
            if (!c.lua.Evaluate(runtime, c.module, values, error) || values.empty() || values.front() != "installed") {
                Fail(c, "module install failed: " + (error.empty() ? std::string("unexpected result") : error), true);
                return Status(CABBIRD_STATUS_V1_FAILED);
            }
            c.installed = true;
            Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, "Lua module installed");
        }
        if (!c.lua.Evaluate(runtime, TickChunk(tick.enabled, tick.logging, fresh), values, error)) {
            // Reinstalling resets the module; retrying a faulting tick every frame would only repeat it.
            c.installed = false;
            Fail(c, "tick failed: " + error, true);
            return Status(CABBIRD_STATUS_V1_FAILED);
        }
        if (values.size() == 1 && values.front() == "missing") {
            c.installed = false;  // The game restarted its Lua VM.
            c.retryInstall = now;
            return Ok();
        }
        if (values.size() != 2) {
            Fail(c, "tick returned " + std::to_string(values.size()) + " values", true);
            return Status(CABBIRD_STATUS_V1_FAILED);
        }
        for (std::string_view lines = values[1]; !lines.empty();) {
            const auto end = lines.find('\n');
            if (end) Log(c, CABBIRD_CORE_LOG_LEVEL_V1_INFO, lines.substr(0, end));
            if (end == lines.npos) break;
            lines.remove_prefix(end + 1);
        }
        c.ticked = true;
        c.lastFailure.clear();
        c.failed.store(false);
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

void CABBIRD_CALL Update(void* raw, double) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        Settings settings;
        { std::scoped_lock lock(c.mutex); settings = c.settings; }
        Tick tick{c, settings.faranta, settings.logging && c.developer.load()};
        if (c.running.load() && (tick.enabled || tick.logging)) static_cast<void>(c.il2cpp->with_runtime(c.il2cpp->user, GameWork, &tick));
        else c.ticked = false;
    } catch (...) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "update failed"); }
}

void CABBIRD_CALL Draw(void* raw, const CabbirdUiServiceV1* ui) noexcept {
    auto& c = *static_cast<Context*>(raw);
    try {
        if (!ui || ui->struct_size < sizeof(*ui) || !ui->checkbox || !ui->text) return;
        const bool developer = ui->developer_mode_enabled && ui->developer_mode_enabled(ui->user) != 0;
        c.developer.store(developer);
        const WindowFrame frame(c.windows, c.window);
        if (!frame) return;
        Settings settings;
        { std::scoped_lock lock(c.mutex); settings = c.settings; }
        bool changed = false;
        int faranta = settings.faranta ? 1 : 0, logging = settings.logging ? 1 : 0;
        if (ui->checkbox(ui->user, StringView(c.text.Text("toggle.faranta", "Faranta - Normal attacks always follow up")),
                &faranta)) {
            settings.faranta = faranta != 0;
            changed = true;
        }
        if (developer && ui->checkbox(ui->user, StringView(c.text.Text("toggle.logging", "Log skill state")), &logging)) {
            settings.logging = logging != 0;
            changed = true;
        }
        if (c.failed.load()) ui->text(ui->user, StringView(c.text.Text("error.lua", "Lua module failed, see the runtime log")));
        if (changed) {
            std::scoped_lock lock(c.mutex);
            c.settings = settings;
            c.config.Queue(Json{{"faranta", settings.faranta}, {"logging", settings.logging}});
        }
    } catch (...) { Log(c, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, "draw failed"); }
}

CabbirdStatusV1 CABBIRD_CALL Load(const CabbirdHostApiV1* host, void** output) noexcept {
    if (!host || !output) return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *output = nullptr;
    try {
        auto c = std::make_unique<Context>(host);
        c->core = Query<CabbirdCoreServiceV1>(host, CABBIRD_CORE_SERVICE_V1_ID);
        c->il2cpp = Query<CabbirdIl2CppServiceV1>(host, CABBIRD_IL2CPP_SERVICE_V1_ID);
        c->windows = Query<CabbirdWindowServiceV1>(host, CABBIRD_WINDOW_SERVICE_V1_ID);
        if (!c->core || !c->core->log || !c->core->plugin_directory || !c->il2cpp || !c->il2cpp->with_runtime ||
            !c->windows || !c->windows->register_window || !c->windows->release_window || !c->windows->begin ||
            !c->windows->end) return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        std::size_t size{};
        auto status = c->core->plugin_directory(c->core->user, nullptr, &size);
        if (!Succeeded(status) && status.code != CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) return status;
        std::string directory(size, '\0');
        status = c->core->plugin_directory(c->core->user, directory.data(), &size);
        if (!Succeeded(status)) return status;
        while (!directory.empty() && directory.back() == '\0') directory.pop_back();
        const auto path = std::filesystem::path(std::u8string_view(
            reinterpret_cast<const char8_t*>(directory.data()), directory.size())) / "assets" / "easy_rotation.lua";
        std::ifstream file(path, std::ios::binary);
        if (file.is_open()) c->module.assign(std::istreambuf_iterator<char>(file), {});
        if (c->module.empty() || c->module.size() > kMaximumModule) {
            const auto shown = path.u8string();
            Log(*c, CABBIRD_CORE_LOG_LEVEL_V1_ERROR, "cannot read the Lua module: " +
                std::string(reinterpret_cast<const char*>(shown.data()), shown.size()));
            return Status(CABBIRD_STATUS_V1_UNAVAILABLE);
        }
        status = c->config.Bind(host, "easy-rotation-settings", ObjectSchema({
            {"faranta", {{"type", "boolean"}}},
            {"logging", {{"type", "boolean"}}}}));
        if (!Succeeded(status)) return status;
        try {
            if (const auto saved = c->config.Read())
                c->settings = {saved->at("faranta").get<bool>(), saved->at("logging").get<bool>()};
        } catch (...) {}
        *output = c.release();
        return Ok();
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

CabbirdStatusV1 CABBIRD_CALL Start(void* raw) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        const auto title = c.text.Text("window.title", "Easy Rotation");
        CabbirdWindowSpecV1 spec{sizeof(spec)};
        spec.id = StringView("easy-rotation"); spec.title = StringView(title);
        spec.initial_width = 360; spec.initial_height = 140;
        spec.minimum_width = 100; spec.minimum_height = 60;
        spec.maximum_width = 8192; spec.maximum_height = 8192;
        const auto result = c.windows->register_window(c.windows->user, &spec, &c.window);
        if (Succeeded(result)) c.running.store(true);
        return result;
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

CabbirdStatusV1 CABBIRD_CALL Stop(void* raw, std::uint32_t) noexcept {
    try {
        auto& c = *static_cast<Context*>(raw);
        c.running.store(false);
        const bool saved = c.config.Stop();
        if (c.window.id) {
            const auto result = c.windows->release_window(c.windows->user, c.window);
            if (!Succeeded(result) && result.code != CABBIRD_STATUS_V1_NOT_FOUND) return result;
            c.window = {};
        }
        return saved ? Ok() : Status(CABBIRD_STATUS_V1_FAILED);
    } catch (...) { return Status(CABBIRD_STATUS_V1_FAILED); }
}

void CABBIRD_CALL Unload(void* raw) noexcept { try { delete static_cast<Context*>(raw); } catch (...) {} }
} // namespace

CABBIRD_SDK_EXPORT CabbirdStatusV1 CABBIRD_CALL CabbirdPluginEntryV1(CabbirdPluginDescriptorV1* descriptor) {
    if (!descriptor || descriptor->struct_size < sizeof(*descriptor) || descriptor->api_major != CABBIRD_PLUGIN_API_V1_MAJOR)
        return Status(CABBIRD_STATUS_V1_INVALID_ARGUMENT);
    *descriptor = {sizeof(*descriptor), CABBIRD_PLUGIN_API_V1_MAJOR, CABBIRD_PLUGIN_API_V1_MINOR,
        StringView("cabbird.easy-rotation"), StringView("Easy Rotation"), StringView("Cabbird / Compeador"),
        StringView("1.0.0"), Load, Start, Stop, Unload, Update, Draw};
    return Ok();
}
