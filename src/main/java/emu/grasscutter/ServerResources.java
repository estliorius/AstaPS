package emu.grasscutter;

import emu.grasscutter.data.ResourceLoader;
import emu.grasscutter.game.managers.cooking.CookingCompoundManager;
import emu.grasscutter.game.managers.cooking.CookingManager;
import emu.grasscutter.server.game.GameServer;
import emu.grasscutter.tools.Tools;

/** Materialize tables before rebuilding services that depend on their identities. */
final class ServerResources {
    private ServerResources() {}

    static void load(GameServer gameServer) throws Exception {
        // Load all resources.
        Grasscutter.updateDayOfWeek();
        ResourceLoader.loadAll();

        // Item identities are available only after ExcelBinOutput has been loaded.
        // CSS and YAML own ordinary chest and scene-point activation rewards.
        emu.grasscutter.game.reward.RewardConfiguration.load();

        // GameServer is constructed before resources load, so cooking/compound default-unlock
        // tables were empty at that point. Rebuild them now that ExcelBinOutput is available.
        CookingManager.initialize();
        CookingCompoundManager.initialize();

        // GachaSystem is constructed before resources load as well. Build its item-derived
        // 4-star pools and resolve the banner fallback pools now that item data exists.
        emu.grasscutter.game.gacha.GachaEpitomizedCompanionHelper.loadGlobalPools();
        gameServer.getGachaSystem().refreshFallbackPools();

        // The game server, and with it the shop system, is built before the resources are, so
        // reload the shop catalog (Excel shop goods + artifact shop) now that game data exists.
        gameServer.getShopSystem().load();

        // Generate handbooks.
        Tools.createGmHandbooks(false);
        // Generate gacha mappings.
        Tools.generateGachaMappings();
    }
}
