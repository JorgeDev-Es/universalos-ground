#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <hyprgraphics/resource/AsyncResourceGatherer.hpp>
#include <hyprgraphics/resource/resources/ImageResource.hpp>

#define private public
#define protected public
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>
#undef protected
#undef private

#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/AsyncResourceGatherer.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <aquamarine/output/Output.hpp>

namespace {

HANDLE                         g_pHandle = nullptr;
std::vector<CHyprSignalListener> g_listeners;
CHyprSignalListener            g_bgReadyListener;

std::string resolveStateFile(const char* filename) {
    if (const char* xdg = std::getenv("XDG_STATE_HOME"); xdg && xdg[0] == '/')
        return std::string(xdg) + "/tacit-boot/" + filename;
    if (const char* home = std::getenv("HOME"); home && home[0] == '/')
        return std::string(home) + "/.local/state/tacit-boot/" + filename;
    return "";
}

void damageAllMonitors() {
    if (!State::monitorState() || !g_pHyprRenderer)
        return;
    for (const auto& m : State::monitorState()->monitors()) {
        if (m)
            g_pHyprRenderer->damageMonitor(m);
    }
}

void tryBlitGroundBgra(PHLMONITOR m) {
    if (!m || !m->m_output || !m->m_output->state)
        return;
    auto& state = m->m_output->state->state();
    if (!state.committed || !state.buffer)
        return;

    const std::string path = resolveStateFile("ground.bgra");
    if (path.empty() || !std::filesystem::exists(path))
        return;

    std::ifstream in(path, std::ios::binary);
    if (!in)
        return;

    uint32_t dims[2] = {0, 0};
    in.read(reinterpret_cast<char*>(dims), sizeof(dims));
    if (!in || dims[0] == 0 || dims[1] == 0)
        return;

    if (static_cast<int>(dims[0]) != static_cast<int>(state.buffer->size.x) ||
        static_cast<int>(dims[1]) != static_cast<int>(state.buffer->size.y))
        return;

    auto [ptr, fmt, stride] = state.buffer->beginDataPtr(0);
    if (!ptr)
        return;

    const size_t rowBytes = static_cast<size_t>(dims[0]) * 4;
    if (rowBytes > static_cast<size_t>(stride)) {
        state.buffer->endDataPtr();
        return;
    }

    auto* dst = reinterpret_cast<char*>(ptr);
    for (uint32_t y = 0; y < dims[1]; ++y) {
        in.read(dst + static_cast<size_t>(y) * stride, static_cast<std::streamsize>(rowBytes));
        if (!in)
            break;
    }
    state.buffer->endDataPtr();
}

} // namespace

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    g_pHandle = handle;

    auto stripPatch = [](const char* ver) -> std::string {
        std::string_view v   = ver;
        auto             dot = v.find_last_of('.');
        return dot == std::string_view::npos ? std::string{v} : std::string{v.substr(0, dot)};
    };
    const std::string hash       = __hyprland_api_get_hash();
    const std::string clientHash = std::format("{}_aq_{}_hu_{}_hg_{}_hc_{}_hlg_{}", GIT_COMMIT_HASH,
                                               stripPatch(AQUAMARINE_VERSION), stripPatch(HYPRUTILS_VERSION),
                                               stripPatch(HYPRGRAPHICS_VERSION), stripPatch(HYPRCURSOR_VERSION),
                                               stripPatch(HYPRLANG_VERSION));
    if (hash != clientHash) {
        HyprlandAPI::addNotification(handle, "[tacit-ground] version mismatch", CHyprColor{1.0f, 0.25f, 0.25f, 1.0f}, 5000);
        throw std::runtime_error("[tacit-ground] built for another Hyprland; not loaded");
    }

    // Check if compositor already has live monitors with frames/buffers
    if (State::monitorState()) {
        for (const auto& m : State::monitorState()->monitors()) {
            if (!m)
                continue;
            if (m->m_output && m->m_output->state && m->m_output->state->state().buffer) {
                if (Log::logger)
                    Log::logger->log(Log::INFO, "tacit-ground: loaded into a running compositor, nothing to do");
                return {"tacit-ground", "Tacit's boot picture as the compositor's first frames", "Tacit", "1.0"};
            }
        }
    }

    if (g_pHyprRenderer && !g_pHyprRenderer->m_backgroundResource) {
        const std::string stillPath = resolveStateFile("still.png");
        if (!stillPath.empty() && std::filesystem::exists(stillPath)) {
            auto res = makeAtomicShared<Hyprgraphics::CImageResource>(stillPath);
            g_pHyprRenderer->m_backgroundResource = res;
            if (res && g_pAsyncResourceGatherer) {
                g_bgReadyListener = res->m_events.finished.listen([]() {
                    damageAllMonitors();
                });
                g_pAsyncResourceGatherer->enqueue(res);
            }
        } else {
            g_pHyprRenderer->m_backgroundResourceFailed = true;
        }
    }

    g_listeners.push_back(Event::bus()->m_events.render.stage.listen([](Event::SRenderStageEvent ev) {
        if (ev.stage != RENDER_PRE_WINDOWS || !ev.monitor || !ev.context || !g_pHyprRenderer)
            return;
        if (ev.monitor->m_background)
            return;
        if (!g_pHyprRenderer->m_backgroundResource)
            return;
        auto tex = g_pHyprRenderer->getBackground(ev.context->get(), ev.monitor);
        if (tex) {
            ev.monitor->m_background = tex;
            if (ev.monitor->m_backgroundOpacity)
                ev.monitor->m_backgroundOpacity->setValueAndWarp(1.f);
        }
    }));

    g_listeners.push_back(Event::bus()->m_events.render.pre.listen([](PHLMONITOR m) {
        tryBlitGroundBgra(m);
    }));

    return {"tacit-ground", "Tacit's boot picture as the compositor's first frames", "Tacit", "1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_bgReadyListener.reset();
    g_listeners.clear();
}
