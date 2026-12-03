#pragma once

#include "../../util/util_env.h"

namespace dxvk::hud {

  inline bool isProcessExcluded() {
    static const bool excluded = [] {
      // MangoHud's executable blocklist, plus the Windows Steam overlay helpers
      // and the WebView2 process, which draws the Epic Games Launcher.
      static constexpr const char* names[] = {
        "Amazon Games UI.exe",
        "Battle.net.exe",
        "BethesdaNetLauncher.exe",
        "CypressLauncher.exe",
        "EACefSubProcess.exe",
        "EADesktop.exe",
        "EALauncher.exe",
        "EALaunchHelper.exe",
        "EpicGamesLauncher.exe",
        "EpicWebHelper.exe",
        "explorer.exe",
        "ffxivlauncher.exe",
        "ffxivlauncher64.exe",
        "FrostyModManager.exe",
        "GalaxyClient.exe",
        "gameoverlayui.exe",
        "gameoverlayui64.exe",
        "gamescope",
        "GardenGate_Launcher.exe",
        "gldriverquery",
        "halloy",
        "iexplore.exe",
        "IGOProxy.exe",
        "IGOProxy64.exe",
        "InsurgencyEAC.exe",
        "KanvasLauncher.exe",
        "LanSlayer_Launcher.exe",
        "Launcher",
        "LeagueClient.exe",
        "LeagueClientUxRender.exe",
        "MarneLauncher.exe",
        "MarvelRivals_Launcher.exe",
        "monado-service",
        "msedgewebview2.exe",
        "Origin.exe",
        "OriginThinSetupInternal.exe",
        "plutonium-launcher-win32.exe",
        "plutonium.exe",
        "REDlauncher.exe",
        "REDprelauncher.exe",
        "RSI Launcher.exe",
        "rundll32.exe",
        "SocialClubHelper.exe",
        "StarCitizen_Launcher.exe",
        "steam",
        "Steam.exe",
        "steamwebhelper",
        "steamwebhelper.exe",
        "tabtip.exe",
        "UplayWebCore.exe",
        "vrcompositor",
        "vulkandriverquery",
      };

      const auto name = env::getExeName();
      for (const char* exe : names) {
        if (str::compareCaseInsensitive(name.c_str(), exe))
          return true;
      }
      return false;
    }();
    return excluded;
  }

}
