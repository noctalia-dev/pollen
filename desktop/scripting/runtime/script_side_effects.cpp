#include "scripting/runtime/script_side_effects.h"

#include "core/log.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "scripting/script_api_context.h"
#include "shell/wayland/clipboard_service.h"

#include <memory>
#include <optional>
#include <utility>

namespace scripting {

  namespace {
    constexpr Logger kLog("script-runtime");

    void showScriptNotification(const ScriptSideEffect& effect, const ScriptEventSink& sink) {
      auto* manager = notify::instance();
      if (manager == nullptr) {
        return;
      }
      InternalNotificationActionHandler actionHandler;
      if (!effect.notificationActions.empty()) {
        actionHandler = [sink, onAction = effect.extra, context = effect.notificationContext](
                            const std::string& actionKey, const std::string& activationToken
                        ) {
          ScriptArgs args{actionKey};
          if (context.has_value()) {
            args.push_back(*context);
          }
          (void)sink(
              NotificationActionEvent{
                  .functionName = onAction, .args = std::move(args), .activationToken = activationToken
              }
          );
        };
      }
      manager->addOrReplace(
          NotificationRequest{
              .appName = "Pollen Desktop",
              .summary = effect.title,
              .body = effect.body,
              .urgency = effect.kind == ScriptSideEffectKind::NotifyError ? Urgency::Critical : Urgency::Normal,
              .origin = NotificationOrigin::Internal,
              .actions = effect.notificationActions,
              .actionHandler = std::move(actionHandler),
          }
      );
    }
  } // namespace

  void applySideEffects(
      const std::vector<ScriptSideEffect>& effects, ScriptApiContext& api, ClipboardService* clipboard,
      const std::function<void(std::string_view)>& togglePanel, const ScriptEventSink& sink
  ) {
    for (const auto& effect : effects) {
      const ScriptCallbackTarget target{.hostId = effect.hostId, .callbackRef = effect.callbackRef};
      switch (effect.kind) {
      case ScriptSideEffectKind::Log:
        kLog.info("{}", effect.title);
        break;
      case ScriptSideEffectKind::NotifyInfo:
      case ScriptSideEffectKind::NotifyError:
        showScriptNotification(effect, sink);
        break;
      case ScriptSideEffectKind::OpenPath:
        (void)net::openFile(effect.title, effect.extra);
        break;
      case ScriptSideEffectKind::RevealPath:
        (void)net::revealFile(effect.title, effect.extra);
        break;
      case ScriptSideEffectKind::CopyToClipboard:
        if (clipboard == nullptr || !clipboard->copyText(effect.title, effect.body)) {
          kLog.warn("scripted clipboard copy failed");
        }
        break;
      case ScriptSideEffectKind::SetWallpaperEnabled:
        api.invokeWallpaperEnabled(effect.title, effect.flag);
        break;
      case ScriptSideEffectKind::SetWallpaper:
        api.invokeSetWallpaper(effect.title, effect.body);
        break;
      case ScriptSideEffectKind::SetWallpaperMask:
        api.invokeSetWallpaperMask(effect.hostId, effect.title, effect.body, effect.extra);
        break;
      case ScriptSideEffectKind::TogglePanel:
        if (togglePanel) {
          togglePanel(effect.title);
        } else {
          api.invokeTogglePanel(effect.title);
        }
        break;
      case ScriptSideEffectKind::OpenPluginSettings:
        api.invokeOpenPluginSettings(effect.title);
        break;
      case ScriptSideEffectKind::LoadSound: {
        auto error = api.invokeLoadSound(effect.hostId, effect.title, effect.body);
        const bool ok = !error.has_value();
        (void)sink(SoundLoadResultEvent{.target = target, .ok = ok, .error = std::move(error).value_or("")});
        break;
      }
      case ScriptSideEffectKind::PlaySound:
        api.invokePlaySound(effect.hostId, effect.title);
        break;
      case ScriptSideEffectKind::IdleWatch:
        api.invokeIdleWatch(
            effect.hostId, effect.callbackRef, effect.timeoutMs, effect.flag,
            [sink, target](bool idle) { (void)sink(IdleWatchEvent{.target = target, .idle = idle}); }
        );
        break;
      case ScriptSideEffectKind::IdleUnwatch:
        api.invokeIdleUnwatch(effect.hostId, effect.callbackRef);
        break;
      case ScriptSideEffectKind::LayerCommand:
        api.invokeLayerCommand(effect.layerCommand, effect.title, effect.layerPatch);
        break;
      case ScriptSideEffectKind::ShowOsd:
        api.invokeShowOsd(effect.title, effect.body, effect.number, effect.flag);
        break;
      case ScriptSideEffectKind::MediaCommand:
        api.invokeMediaCommand(effect.mediaCommand, effect.number.value_or(0.0));
        break;
      case ScriptSideEffectKind::NightLightCommand:
        api.invokeNightLightCommand(effect.nightLightCommand, effect.flag);
        break;
      case ScriptSideEffectKind::NightLightWatch:
        api.watchNightLight(effect.hostId, effect.callbackRef, [sink, target](ScriptNightLightState state) {
          (void)sink(NightLightWatchEvent{.target = target, .state = std::move(state)});
        });
        break;
      case ScriptSideEffectKind::NightLightUnwatch:
        api.unwatchNightLight(effect.hostId, effect.callbackRef);
        break;
      case ScriptSideEffectKind::CompositorSubscribe:
        api.invokeCompositorSubscribe(
            effect.hostId, effect.callbackRef, effect.compositorEvents,
            [sink, target](std::string_view name, std::shared_ptr<const nlohmann::json> data) {
              return sink(CompositorEvent{.target = target, .name = std::string(name), .data = std::move(data)});
            }
        );
        break;
      case ScriptSideEffectKind::CompositorUnsubscribe:
        api.invokeCompositorUnsubscribe(effect.hostId, effect.callbackRef);
        break;
      case ScriptSideEffectKind::NightLightTemperature:
        api.invokeNightLightTemperature(
            effect.hostId, effect.number.has_value() ? std::optional(static_cast<int>(*effect.number)) : std::nullopt
        );
        break;
      }
    }
  }

} // namespace scripting
