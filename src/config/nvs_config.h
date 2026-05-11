/*
 * SparkMiner - NVS Configuration
 * Persistent settings storage using ESP32 NVS
 *
 * Based on BitsyMiner by Justin Williams (GPL v3)
 */

#ifndef NVS_CONFIG_H
#define NVS_CONFIG_H

#include <Arduino.h>
#include <board_config.h>

/**
 * Miner configuration structure
 * Stored in NVS for persistence across reboots
 */
typedef struct {
    // WiFi settings
    char ssid[MAX_SSID_LENGTH + 1];
    char wifiPassword[MAX_PASSWORD_LEN + 1];

    // Primary pool
    char poolUrl[MAX_POOL_URL_LEN + 1];
    uint16_t poolPort;
    char wallet[MAX_WALLET_LEN + 1];
    char poolPassword[MAX_PASSWORD_LEN + 1];

    // Backup pool
    char backupPoolUrl[MAX_POOL_URL_LEN + 1];
    uint16_t backupPoolPort;
    char backupWallet[MAX_WALLET_LEN + 1];
    char backupPoolPassword[MAX_PASSWORD_LEN + 1];

    // Display settings
    uint8_t brightness;
    uint16_t screenTimeout;
    uint8_t rotation;       // Screen rotation (0-3)
    bool displayEnabled;
    bool invertColors;      // Invert display colors
    int8_t timezoneOffset;  // UTC offset in hours (-12 to +14)

    // Miner settings
    char workerName[32];
    double targetDifficulty;

    // Stats API settings
    // Priority: statsApiUrl > statsProxyUrl > enableHttpsStats
    // 1. statsApiUrl: Custom HTTP endpoint returning all stats (e.g., stratum proxy /stats)
    // 2. statsProxyUrl: HTTP proxy with SSL bumping for external HTTPS APIs
    // 3. enableHttpsStats: Direct HTTPS (unstable, impacts hashrate)
    bool statsEnabled;          // Master enable/disable for live stats (default: true)
    char statsApiUrl[128];      // Custom unified stats API endpoint (HTTP, no SSL)
    char statsProxyUrl[128];    // HTTP proxy for stats APIs (supports auth)
    bool enableHttpsStats;      // Manual override for direct HTTPS (default: false)

    // Phase 3 P3.3: Pool failover toggle (default true).
    // When false, stratum will keep retrying the primary forever instead of
    // falling back to the secondary. A buyer who insists on a specific pool
    // (e.g., a custom proxy with stats endpoint) can set this off.
    bool usePoolFailover;

    // Checksum for validation
    uint32_t checksum;
} miner_config_t;

/**
 * Persistent mining statistics structure
 * Saved periodically to NVS to survive reboots
 * Uses wear-leveling strategy: save every 1 hour or on clean shutdown
 */
#define STATS_MAGIC 0x53544154  // "STAT"

typedef struct __attribute__((packed)) {
    uint64_t lifetimeHashes;    // Total hashes computed across all sessions
    uint32_t lifetimeShares;    // Total shares submitted
    uint32_t lifetimeAccepted;  // Total accepted shares
    uint32_t lifetimeRejected;  // Total rejected shares
    uint32_t lifetimeBlocks;    // Blocks found (the lottery win!)
    uint32_t totalUptimeSeconds;// Total mining uptime
    double bestDifficultyEver;  // Best difficulty ever achieved
    uint32_t sessionCount;      // Number of boot cycles
    uint32_t magic;             // Magic value for validation
    uint32_t checksum;          // Checksum for data integrity
} mining_persistence_t;

/**
 * Initialize NVS configuration subsystem
 */
void nvs_config_init();

/**
 * Load configuration from NVS
 * @param config Pointer to config structure to fill
 * @return true if loaded successfully, false if defaults used
 */
bool nvs_config_load(miner_config_t *config);

/**
 * Save configuration to NVS
 * @param config Pointer to config structure to save
 * @return true if saved successfully
 */
bool nvs_config_save(const miner_config_t *config);

/**
 * Reset configuration to defaults
 * @param config Pointer to config structure to reset
 */
void nvs_config_reset(miner_config_t *config);

/**
 * Get global configuration instance
 */
miner_config_t* nvs_config_get();

/**
 * Check if configuration is valid (has wallet set)
 */
bool nvs_config_is_valid();

// ============================================================
// Persistent Stats API
// ============================================================

/**
 * Load persistent stats from NVS
 * @param stats Pointer to stats structure to fill
 * @return true if loaded successfully, false if no saved stats
 */
bool nvs_stats_load(mining_persistence_t *stats);

/**
 * Save persistent stats to NVS
 * Call sparingly (every 1 hour) to avoid flash wear
 * @param stats Pointer to stats structure to save
 * @return true if saved successfully
 */
bool nvs_stats_save(const mining_persistence_t *stats);

/**
 * Get global persistent stats instance
 */
mining_persistence_t* nvs_stats_get();

/**
 * Update persistent stats from current session
 * Call periodically (every 1 hour) and on shutdown
 * @param currentHashes Hashes from current session
 * @param currentShares Shares from current session
 * @param currentAccepted Accepted from current session
 * @param currentRejected Rejected from current session
 * @param currentBlocks Blocks from current session
 * @param sessionSeconds Uptime of current session
 * @param bestDiff Best difficulty this session
 */
void nvs_stats_update(uint64_t currentHashes, uint32_t currentShares,
                      uint32_t currentAccepted, uint32_t currentRejected,
                      uint32_t currentBlocks, uint32_t sessionSeconds,
                      double bestDiff);

// ============================================================
// NovaMiner Operational Stats (Phase 3 P3.4)
// ============================================================
// Stored in a SEPARATE NVS namespace ("novaminer_stats") from the legacy
// mining_persistence_t (which lives in "sparkminer" and stores hash/share/
// uptime/best-diff counters). This struct only holds fields the legacy
// store does NOT have — reboots / watchdog recoveries / WiFi disconnects /
// pool switches / max temperature / first-boot timestamp / crash reason.
//
// Burn-in screen aggregates both namespaces; do not duplicate the legacy
// fields here.

#define NM_OPS_STATS_MAGIC 0x4E4D5354  // "NMST"
#define NM_OPS_CRASH_REASON_LEN 32

typedef struct __attribute__((packed)) {
    uint16_t totalReboots;              // Counts every boot (sessionCount mirror — handy here too)
    uint16_t totalWatchdogRecoveries;   // ESP.restart() from mining-task hang
    uint16_t totalWifiDisconnects;      // STA_DISCONNECTED events seen
    uint16_t totalPoolSwitches;         // Failover primary->secondary or back
    uint8_t  maxTempCelsiusSeen;        // High-water mark for chip temperature
    uint8_t  _pad[3];                   // align next field to 4 bytes
    uint32_t firstBootTimestamp;        // Unix epoch of very first boot (0 if NTP wasn't ready yet)
    char     lastCrashReason[NM_OPS_CRASH_REASON_LEN];
    uint32_t magic;
    uint32_t checksum;
} nm_ops_stats_t;

/** Initialize operational-stats subsystem. Loads from NVS (or zeros). */
void nm_ops_stats_init();

/** Get pointer to cached operational stats (always valid after init). */
nm_ops_stats_t* nm_ops_stats_get();

/** Force a save to NVS now. Returns true on success. */
bool nm_ops_stats_save();

/** Returns true and clears the flag if the cached struct has changed since
 *  the last successful save. Used by the periodic-save tick. */
bool nm_ops_stats_take_dirty();

/** Increment counter helpers. Each marks the cache as dirty. */
void nm_ops_stats_inc_reboots();
void nm_ops_stats_inc_watchdog_recoveries();
void nm_ops_stats_inc_wifi_disconnects();
void nm_ops_stats_inc_pool_switches();

/** Update the chip-temperature high-water mark. */
void nm_ops_stats_update_max_temp(uint8_t tempC);

/** Set the last-crash-reason string (truncated to NM_OPS_CRASH_REASON_LEN-1). */
void nm_ops_stats_set_crash_reason(const char *reason);

/** Set first_boot_timestamp ONLY if it is still zero. */
void nm_ops_stats_set_first_boot_timestamp_if_unset(uint32_t epoch);

/** Wipe the entire ops-stats namespace. Used by the burn-in "Reset Stats"
 *  button before shipping a unit to its buyer. */
void nm_ops_stats_factory_reset();

#endif // NVS_CONFIG_H
