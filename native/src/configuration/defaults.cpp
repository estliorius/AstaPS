#include "detail.hpp"

#include <array>
#include <stdexcept>

#include <openssl/evp.h>
#include <openssl/rand.h>

namespace io::xiaohua::configuration::detail {
namespace {

// Version 18 ConfigContainer values, excluding per-installation credentials.
// Bind missing listener addresses to loopback. Operators can opt into a LAN bind.
const json& legacy_defaults() {
    static const auto settings = json::parse(R"json({
  "folderStructure": {
    "resources": "./resources/",
    "data": "./data/",
    "packets": "./packets/",
    "scripts": "resources:Scripts/",
    "plugins": "./plugins/",
    "cache": "./cache/"
  },
  "databaseInfo": {
    "server": {"connectionUri": "mongodb://localhost:27017", "collection": "grasscutter"},
    "game": {"connectionUri": "mongodb://localhost:27017", "collection": "grasscutter"}
  },
  "language": {"language": "en", "fallback": "en_US", "document": "EN"},
  "account": {
    "autoCreate": false,
    "EXPERIMENTAL_RealPassword": false,
    "useIntegrationPassword": false,
    "defaultPermissions": [],
    "maxPlayer": -1
  },
  "server": {
    "debugWhitelist": [],
    "debugBlacklist": [],
    "runMode": "HYBRID",
    "logCommands": false,
    "fastRequire": true,
    "http": {
      "startImmediately": false,
      "bindAddress": "127.0.0.1",
      "bindPort": 8088,
      "accessAddress": "127.0.0.1",
      "accessPort": 0,
      "encryption": {
        "useEncryption": false,
        "useInRouting": false,
        "keystore": "./keystore.p12",
        "keystorePassword": "123456"
      },
      "policies": {"cors": {"enabled": true, "allowedOrigins": ["*"]}},
      "files": {"indexFile": "./index.html"},
      "webConsole": {"enabled": false, "sessionHours": 12}
    },
    "game": {
      "watchdog": {
        "enableDatabaseMonitor": true,
        "databaseCheckIntervalSeconds": 10,
        "enableAutoRestart": false,
        "autoRestartIntervalHours": 24
      },
      "bindAddress": "127.0.0.1",
      "bindPort": 22101,
      "accessAddress": "127.0.0.1",
      "accessPort": 0,
      "useUniquePacketKey": true,
      "useXorEncryption": true,
      "loadEntitiesForPlayerRange": 300,
      "enableScriptInBigWorld": true,
      "enableConsole": true,
      "asyncLogin": true,
      "tickRateMs": 200,
      "kcpInterval": 20,
      "logPackets": "NONE",
      "isShowPacketPayload": false,
      "isShowPacketRawFields": false,
      "isShowLoopPackets": false,
      "cacheSceneEntitiesEveryRun": false,
      "gameOptions": {
        "inventoryLimits": {
          "weapons": 2147483647,
          "relics": 2147483647,
          "materials": 2147483647,
          "furniture": 2147483647,
          "tpsWeapons": 2147483647,
          "all": 2147483647,
          "stackableItems": 2147483647
        },
        "avatarLimits": {"singlePlayerTeam": 4, "multiplayerTeam": 4},
        "sceneEntityLimit": 1000,
        "iceCreature": {"areaLimitOverride": 0, "unlimitedMaterial": false},
        "isPreventEntityError": true,
        "watchGachaConfig": false,
        "enableShopItems": true,
        "unlockAllOpenStatesOnLogin": false,
        "mapFogEnabled": true,
        "artifactShop": {
          "enabled": true,
          "shopId": 1004,
          "costMora": 20000,
          "costPrimogems": 0,
          "costItemId": 0,
          "costItemCount": 0,
          "buyLimit": 0,
          "artifactLevel": 20,
          "critWeight": 8.0,
          "damageWeight": 3.0,
          "highRollBias": 3.0
        },
        "staminaUsage": true,
        "energyUsage": true,
        "fishhookTeleport": true,
        "trialCostumes": false,
        "firstLoginCutscene": 0,
        "disableCutscenes": false,
        "newAccountIntro": {
          "enabled": true,
          "doSetPlayerBornDataNotify": 0,
          "setPlayerBornDataRsp": 0,
          "fallbackSeconds": 0
        },
        "questing": {"enabled": true, "triggerAllOnLogin": false},
        "resinOptions": {"resinUsage": false, "cap": 1600, "rechargeTime": 180},
        "rates": {"adventureExp": 1.0, "mora": 1.0},
        "tower": {
          "scheduleId": 0,
          "rotate": false,
          "rotationPool": 12,
          "skipEntranceFloors": true
        },
        "handbook": {
          "enable": false,
          "allowCommands": true,
          "limits": {"enabled": false, "interval": 3, "maxRequests": 10, "maxEntities": 25},
          "server": {"enforced": false, "address": "127.0.0.1", "port": 443, "canChange": true}
        },
        "birthdayMail": {
          "enabled": true,
          "expireDays": 7,
          "gifts": [{"itemId": 202, "count": 10000000}, {"itemId": 201, "count": 600000}]
        },
        "watermark": {"cmdId": 0, "payloadField": 0}
      },
      "joinOptions": {
        "welcomeEmotes": [2007, 1002, 4010],
        "welcomeMessage": "Welcome to AstaPS",
        "welcomeMail": {
          "title": "Welcome to AstaPS 7.3.0",
          "content": "Hi there!\r\nWelcome to AstaPS!\n",
          "sender": "AstaPS",
          "items": []
        }
      },
      "serverAccount": {
        "avatarId": 10000007,
        "nameCardId": 210001,
        "adventureRank": 1,
        "worldLevel": 0,
        "nickName": "AstaPS",
        "signature": "Welcome to AstaPS"
      },
      "dpsAccount": {
        "avatarId": 10000007,
        "nameCardId": 210001,
        "adventureRank": 60,
        "worldLevel": 0,
        "nickName": "DPS",
        "signature": "Send dps30 to start, dpsstop to end early"
      },
      "visionOptions": [
        {"name": "VISION_LEVEL_NORMAL", "visionRange": 80, "gridWidth": 20},
        {"name": "VISION_LEVEL_LITTLE_REMOTE", "visionRange": 16, "gridWidth": 40},
        {"name": "VISION_LEVEL_REMOTE", "visionRange": 1000, "gridWidth": 250},
        {"name": "VISION_LEVEL_SUPER", "visionRange": 4000, "gridWidth": 1000},
        {"name": "VISION_LEVEL_NEARBY", "visionRange": 40, "gridWidth": 20},
        {"name": "VISION_LEVEL_SUPER_NEARBY", "visionRange": 20, "gridWidth": 20}
      ]
    },
    "threadPools": {
      "enabled": true,
      "pools": {
        "DATABASE_ACCOUNT": {
          "coreThreads": -1,
          "maxThreads": -1,
          "queueCapacity": -1,
          "keepAliveSeconds": -1
        },
        "DATABASE_DEFAULT": {
          "coreThreads": -1,
          "maxThreads": -1,
          "queueCapacity": -1,
          "keepAliveSeconds": -1
        },
        "DATABASE_GROUP": {
          "coreThreads": -1,
          "maxThreads": -1,
          "queueCapacity": -1,
          "keepAliveSeconds": -1
        },
        "DATABASE_ITEM": {
          "coreThreads": -1,
          "maxThreads": -1,
          "queueCapacity": -1,
          "keepAliveSeconds": -1
        }
      }
    },
    "dispatch": {
      "bindAddress": "127.0.0.1",
      "bindPort": 1111,
      "regions": [],
      "dispatchUrl": "ws://127.0.0.1:1111",
      "defaultName": "AstaPS",
      "logRequests": "NONE"
    },
    "debugMode": {
      "serverLoggerLevel": {"levelInt": 10000, "levelStr": "DEBUG"},
      "servicesLoggersLevel": {"levelInt": 20000, "levelStr": "INFO"},
      "logPackets": "ALL",
      "isShowPacketPayload": false,
      "isShowPacketRawFields": false,
      "isShowLoopPackets": false,
      "logRequests": "ALL"
    }
  }
})json");
    return settings;
}

// Keep fresh native installations independent of legacy path, database,
// resource and credential settings. Defaults here are all read by Settings.
const json& native_defaults() {
    static const auto settings = json::parse(R"json({
  "account": {"maxPlayer": -1},
  "native": {
    "database": "astaps.sqlite3",
    "allowPlaintext": false,
    "allowRegistration": false,
    "localKcp": false,
    "metrics": false,
    "playerConsole": false,
    "workers": 4,
    "queueSize": 64,
    "sessionHours": 24
  },
  "server": {
    "runMode": "HYBRID",
    "dispatch": {"regions": []},
    "http": {
      "bindAddress": "127.0.0.1",
      "bindPort": 8088,
      "encryption": {"useEncryption": false}
    },
    "game": {
      "bindAddress": "127.0.0.1",
      "bindPort": 22101,
      "accessAddress": "127.0.0.1",
      "accessPort": 0,
      "tickRateMs": 200,
      "watchdog": {
        "enableDatabaseMonitor": true,
        "databaseCheckIntervalSeconds": 10,
        "enableAutoRestart": false,
        "autoRestartIntervalHours": 24
      }
    }
  }
})json");
    return settings;
}

std::string new_key() {
    std::array<unsigned char, 32> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        throw std::runtime_error("Cannot generate dispatch credentials");
    }
    std::array<unsigned char, 4 * ((bytes.size() + 2) / 3) + 1> encoded{};
    const int size = EVP_EncodeBlock(encoded.data(), bytes.data(), static_cast<int>(bytes.size()));
    if (size <= 0) throw std::runtime_error("Cannot encode dispatch credentials");
    return {reinterpret_cast<const char*>(encoded.data()), static_cast<std::size_t>(size)};
}

// Replace only absent/null defaults. Arrays are operator-owned and must remain
// intact, including empty arrays and extension fields on individual entries.
void fill(json& target, const json& source) {
    for (const auto& [name, value] : source.items()) {
        auto& entry = target[name];
        if (entry.is_null()) {
            entry = value;
        } else if (value.is_object()) {
            if (!entry.is_object()) throw std::runtime_error("Expected configuration section");
            fill(entry, value);
        } else if (value.is_number_integer()) {
            auto parsed = integer(entry);
            if (!parsed) throw std::runtime_error("Invalid integer configuration field");
            entry = *parsed;
        } else if ((value.is_array() && !entry.is_array()) || (value.is_string() && !entry.is_string())
                   || (value.is_boolean() && !entry.is_boolean()) || (value.is_number() && !entry.is_number())) {
            throw std::runtime_error("Invalid configuration field");
        }
    }
}

} // namespace

void fill_defaults(json& settings, bool creating) {
    const bool native = creating || settings.contains("native");
    if (native && !creating && !settings.at("native").is_object())
        throw std::runtime_error("Expected native configuration section");
    fill(settings, native ? native_defaults() : legacy_defaults());
    settings["version"] = current_version;
    auto& dispatch = settings["server"]["dispatch"];
    if (!native) {
        for (const auto* key : {"encryptionKey", "dispatchKey"}) {
            if (dispatch[key].is_null()) dispatch[key] = new_key();
        }
        return;
    }
    // Existing and converted instances remain opt-in. Only new installations
    // get the local player console without an explicit setting.
    if (creating) settings["native"]["playerConsole"] = true;
    for (auto& region : dispatch["regions"]) {
        if (region.is_object() && region.contains("Port")) {
            auto port = integer(region["Port"]);
            if (!port) throw std::runtime_error("Invalid region port");
            region["Port"] = *port;
        }
    }
}

} // namespace io::xiaohua::configuration::detail
