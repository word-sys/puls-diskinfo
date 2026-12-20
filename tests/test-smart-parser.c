/*
 * test-smart-parser.c
 *
 * Unit tests verifying smartctl JSON parsing across NVMe, SATA SSD, HDD, and failing drives.
 *
 * Copyright (C) 2026 Barın Güzeldemirci
 */

#include <glib.h>
#include <gio/gio.h>
#include "puls-smart-parser.h"
#include "puls-smart-data.h"

#ifndef TEST_FIXTURES_DIR
#define TEST_FIXTURES_DIR "tests/fixtures"
#endif

GResource *puls_diskinfo_get_resource (void);

static gchar *
load_fixture (const gchar *filename)
{
    g_autofree gchar *res_path = g_strdup_printf ("/io/github/puls/diskinfo/fixtures/%s", filename);
    GError *error = NULL;
    GBytes *bytes = g_resources_lookup_data (res_path, G_RESOURCE_LOOKUP_FLAGS_NONE, &error);
    if (bytes) {
        gsize size = 0;
        const gchar *data = g_bytes_get_data (bytes, &size);
        gchar *content = g_strndup (data, size);
        g_bytes_unref (bytes);
        return content;
    }
    g_clear_error (&error);

    g_autofree gchar *path = g_build_filename (TEST_FIXTURES_DIR, filename, NULL);
    gchar *content = NULL;

    if (!g_file_get_contents (path, &content, NULL, &error)) {
        g_error ("Failed to load test fixture '%s': %s", path, error->message);
        g_clear_error (&error);
        return NULL;
    }

    return content;
}

static void
test_parser_nvme_samsung (void)
{
    g_autofree gchar *json = load_fixture ("nvme-samsung-980.json");
    g_assert_nonnull (json);

    GError *error = NULL;
    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (json, &error);
    g_assert_no_error (error);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, "Samsung SSD 980 PRO 1TB");
    g_assert_cmpstr (puls_smart_data_get_serial_number (data), ==, "S5GXNF0R123456K");
    g_assert_cmpstr (puls_smart_data_get_firmware_version (data), ==, "5B2QGXA7");
    g_assert_cmpuint (puls_smart_data_get_capacity_bytes (data), ==, 1000204886016ULL);
    g_assert_cmpint (puls_smart_data_get_temperature (data), ==, 38);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (data), ==, 4210);
    g_assert_cmpuint (puls_smart_data_get_power_cycle_count (data), ==, 842);
    g_assert_cmpint (puls_smart_data_get_health (data), ==, PULS_HEALTH_GOOD);
    g_assert_cmpint (puls_smart_data_get_health_percent (data), ==, 99);

    PulsNvmeHealth *nvme = puls_smart_data_get_nvme_health (data);
    g_assert_nonnull (nvme);
    g_assert_cmpuint (nvme->critical_warning, ==, 0);
    g_assert_cmpuint (nvme->percentage_used, ==, 1);
}

static void
test_parser_sata_crucial (void)
{
    g_autofree gchar *json = load_fixture ("sata-crucial-mx500.json");
    g_assert_nonnull (json);

    GError *error = NULL;
    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (json, &error);
    g_assert_no_error (error);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, "Crucial_CT500MX500SSD1");
    g_assert_cmpstr (puls_smart_data_get_serial_number (data), ==, "2145E5F67890");
    g_assert_cmpuint (puls_smart_data_get_capacity_bytes (data), ==, 500107862016ULL);
    g_assert_cmpint (puls_smart_data_get_rotation_rpm (data), ==, 0);
    g_assert_cmpint (puls_smart_data_get_temperature (data), ==, 41);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (data), ==, 18450);
    g_assert_true (puls_smart_data_get_supports_trim (data));
    g_assert_true (puls_smart_data_get_supports_ncq (data));
    g_assert_cmpint (puls_smart_data_get_health (data), ==, PULS_HEALTH_GOOD);

    GArray *attrs = puls_smart_data_get_ata_attributes (data);
    g_assert_nonnull (attrs);
    g_assert_cmpuint (attrs->len, >, 0);
}

static void
test_parser_hdd_seagate (void)
{
    g_autofree gchar *json = load_fixture ("hdd-seagate-ironwolf.json");
    g_assert_nonnull (json);

    GError *error = NULL;
    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (json, &error);
    g_assert_no_error (error);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, "ST8000VN004-2M2101");
    g_assert_cmpstr (puls_smart_data_get_serial_number (data), ==, "WSD3X99A");
    g_assert_cmpuint (puls_smart_data_get_capacity_bytes (data), ==, 8001563222016ULL);
    g_assert_cmpint (puls_smart_data_get_rotation_rpm (data), ==, 7200);
    g_assert_cmpint (puls_smart_data_get_temperature (data), ==, 34);
    g_assert_cmpstr (puls_smart_data_get_form_factor (data), ==, "3.5 inches");
    g_assert_cmpint (puls_smart_data_get_health (data), ==, PULS_HEALTH_GOOD);
}

static void
test_parser_caution_drive (void)
{
    g_autofree gchar *json = load_fixture ("caution-drive.json");
    g_assert_nonnull (json);

    GError *error = NULL;
    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (json, &error);
    g_assert_no_error (error);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, "Samsung SSD 970 EVO Plus 500GB");
    g_assert_cmpint (puls_smart_data_get_health (data), ==, PULS_HEALTH_CAUTION);
}

static void
test_parser_failing_drive (void)
{
    g_autofree gchar *json = load_fixture ("failing-drive.json");
    g_assert_nonnull (json);

    GError *error = NULL;
    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (json, &error);
    g_assert_no_error (error);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, "WDC WD10EZEX-00WN4A0");
    g_assert_cmpint (puls_smart_data_get_health (data), ==, PULS_HEALTH_BAD);
}

static void
test_parser_invalid_json (void)
{
    GError *error = NULL;
    g_autoptr(PulsSmartData) data1 = puls_smart_parser_parse_json ("{ bad_syntax: 123", &error);
    g_assert_null (data1);
    g_assert_nonnull (error);
    g_clear_error (&error);

    g_autoptr(PulsSmartData) data2 = puls_smart_parser_parse_json ("[1, 2, 3]", &error);
    g_assert_null (data2);
    g_assert_nonnull (error);
    g_clear_error (&error);
}

typedef struct {
    PulsSmartDeviceType  winning_type;
    const gchar         *success_json;
    const gchar         *failure_json;
    guint                call_count;
    PulsSmartDeviceType  called_types[PULS_SMART_USB_PROBE_MAX_STEPS];
} MockUsbProbeCtx;

static gchar *
mock_usb_probe_fn (const gchar         *device_path G_GNUC_UNUSED,
                   PulsSmartDeviceType  dev_type,
                   gpointer             user_data,
                   GError             **error G_GNUC_UNUSED)
{
    MockUsbProbeCtx *ctx = user_data;
    if (ctx->call_count < PULS_SMART_USB_PROBE_MAX_STEPS)
        ctx->called_types[ctx->call_count] = dev_type;
    ctx->call_count++;

    if (dev_type == ctx->winning_type && ctx->success_json != NULL)
        return g_strdup (ctx->success_json);

    return ctx->failure_json ? g_strdup (ctx->failure_json) : NULL;
}

static void
test_parser_usb_bridge_resolver (void)
{
    /* 1. Flag mapping */
    g_assert_null (puls_smart_device_type_to_flag (PULS_SMART_DEVTYPE_AUTO));
    g_assert_cmpstr (puls_smart_device_type_to_flag (PULS_SMART_DEVTYPE_SAT), ==, "sat");
    g_assert_cmpstr (puls_smart_device_type_to_flag (PULS_SMART_DEVTYPE_SNT_ASMEDIA), ==, "sntasmedia");
    g_assert_cmpstr (puls_smart_device_type_to_flag (PULS_SMART_DEVTYPE_SNT_JMICRON), ==, "sntjmicron");
    g_assert_cmpstr (puls_smart_device_type_to_flag (PULS_SMART_DEVTYPE_SNT_REALTEK), ==, "sntrealtek");

    /* 2. USB VID/PID bridge chipset prediction */
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("174c", "2362", NULL), ==, PULS_SMART_DEVTYPE_SNT_ASMEDIA);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("174C", "55AA", NULL), ==, PULS_SMART_DEVTYPE_SAT);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("0bda", "9210", NULL), ==, PULS_SMART_DEVTYPE_SNT_REALTEK);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("152d", "0583", NULL), ==, PULS_SMART_DEVTYPE_SNT_JMICRON);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("152d", "0578", NULL), ==, PULS_SMART_DEVTYPE_SAT);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("05e3", "0749", NULL), ==, PULS_SMART_DEVTYPE_SAT);
    g_assert_cmpint (puls_smart_device_type_from_usb_ids ("ffff", "0001", NULL), ==, PULS_SMART_DEVTYPE_AUTO);

    /* 3. Ordered sequence deduplication and VID/PID prioritization */
    PulsSmartDeviceType order[PULS_SMART_USB_PROBE_MAX_STEPS] = { 0 };
    guint n = puls_smart_build_usb_probe_order (NULL, NULL, order, G_N_ELEMENTS (order));
    g_assert_cmpuint (n, ==, 5);
    g_assert_cmpint (order[0], ==, PULS_SMART_DEVTYPE_AUTO);
    g_assert_cmpint (order[1], ==, PULS_SMART_DEVTYPE_SAT);
    g_assert_cmpint (order[2], ==, PULS_SMART_DEVTYPE_SNT_ASMEDIA);
    g_assert_cmpint (order[3], ==, PULS_SMART_DEVTYPE_SNT_JMICRON);
    g_assert_cmpint (order[4], ==, PULS_SMART_DEVTYPE_SNT_REALTEK);

    PulsUsbBridgeInfo asm_info = {
        .vendor_id = "174c",
        .product_id = "2362",
        .bridge_chip = "ASMedia ASM2362 NVMe-USB Bridge",
    };
    n = puls_smart_build_usb_probe_order (&asm_info, NULL, order, G_N_ELEMENTS (order));
    g_assert_cmpuint (n, ==, 5);
    g_assert_cmpint (order[0], ==, PULS_SMART_DEVTYPE_AUTO);
    g_assert_cmpint (order[1], ==, PULS_SMART_DEVTYPE_SNT_ASMEDIA);
    g_assert_cmpint (order[2], ==, PULS_SMART_DEVTYPE_SAT);

    /* 4. Version/capability gating via PulsSmartctlCaps */
    PulsSmartctlCaps caps_70 = {
        .available = TRUE,
        .major = 7,
        .minor = 0,
        .supports_sat = TRUE,
    };
    n = puls_smart_build_usb_probe_order (&asm_info, &caps_70, order, G_N_ELEMENTS (order));
    g_assert_cmpuint (n, ==, 2);
    g_assert_cmpint (order[0], ==, PULS_SMART_DEVTYPE_AUTO);
    g_assert_cmpint (order[1], ==, PULS_SMART_DEVTYPE_SAT);

    /* 5. Usable JSON detection vs unknown-bridge stub */
    const gchar *unknown_bridge_json =
        "{"
        "  \"smartctl\": {"
        "    \"exit_status\": 1,"
        "    \"messages\": [{"
        "      \"string\": \"/dev/sdb: Unknown USB bridge [0x174c:0x2362]\\nPlease specify device type with the -d option.\","
        "      \"severity\": \"error\""
        "    }]"
        "  }"
        "}";
    const gchar *usb_nvme_json =
        "{"
        "  \"smartctl\": { \"exit_status\": 0 },"
        "  \"device\": { \"name\": \"/dev/sdb\", \"type\": \"sntasmedia\" },"
        "  \"model_name\": \"WD Black SN770 USB\","
        "  \"serial_number\": \"USB-NVME-001\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"temperature\": { \"current\": 41 },"
        "  \"nvme_smart_health_information_log\": {"
        "    \"critical_warning\": 0,"
        "    \"temperature\": 41,"
        "    \"available_spare\": 100,"
        "    \"percentage_used\": 2,"
        "    \"power_on_hours\": 120"
        "  }"
        "}";

    g_assert_false (puls_smart_json_has_device_data (NULL));
    g_assert_false (puls_smart_json_has_device_data ("{ invalid"));
    g_assert_false (puls_smart_json_has_device_data (unknown_bridge_json));
    g_assert_true (puls_smart_json_has_device_data (usb_nvme_json));
    g_assert_true (puls_smart_json_has_device_data (
        "{\"smartctl\":{\"exit_status\":2,\"messages\":[{\"string\":\"Device is in STANDBY mode, exit(2)\"}]}}"));

    /* 6. Full fallback chain starting from AUTO -> sat -> sntasmedia */
    MockUsbProbeCtx ctx1 = {
        .winning_type = PULS_SMART_DEVTYPE_SNT_ASMEDIA,
        .success_json = usb_nvme_json,
        .failure_json = unknown_bridge_json,
    };
    PulsSmartDeviceType resolved = PULS_SMART_DEVTYPE_AUTO;
    GError *err = NULL;
    g_autofree gchar *resolved_json = puls_smart_resolve_usb_bridge_json (
        "/dev/sdb", NULL, NULL, NULL, mock_usb_probe_fn, &ctx1, &resolved, &err);
    g_assert_no_error (err);
    g_assert_nonnull (resolved_json);
    g_assert_cmpint (resolved, ==, PULS_SMART_DEVTYPE_SNT_ASMEDIA);
    g_assert_cmpuint (ctx1.call_count, ==, 3);
    g_assert_cmpint (ctx1.called_types[0], ==, PULS_SMART_DEVTYPE_AUTO);
    g_assert_cmpint (ctx1.called_types[1], ==, PULS_SMART_DEVTYPE_SAT);
    g_assert_cmpint (ctx1.called_types[2], ==, PULS_SMART_DEVTYPE_SNT_ASMEDIA);

    g_autoptr(PulsSmartData) parsed = puls_smart_parser_parse_json (resolved_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (parsed);
    g_assert_cmpstr (puls_smart_data_get_model_name (parsed), ==, "WD Black SN770 USB");
    g_assert_cmpint (puls_smart_data_get_health (parsed), ==, PULS_HEALTH_GOOD);

    /* 7. VID/PID hint + pre-fetched initial_auto_json avoids redundant probes */
    PulsUsbBridgeInfo rtl_info = {
        .vendor_id = "0bda",
        .product_id = "9210",
        .bridge_chip = "Realtek RTL9210B NVMe/SATA Bridge",
    };
    MockUsbProbeCtx ctx2 = {
        .winning_type = PULS_SMART_DEVTYPE_SNT_REALTEK,
        .success_json = usb_nvme_json,
        .failure_json = unknown_bridge_json,
    };
    resolved = PULS_SMART_DEVTYPE_AUTO;
    g_autofree gchar *rtl_json = puls_smart_resolve_usb_bridge_json (
        "/dev/sdc", &rtl_info, NULL, unknown_bridge_json, mock_usb_probe_fn, &ctx2, &resolved, &err);
    g_assert_no_error (err);
    g_assert_nonnull (rtl_json);
    g_assert_cmpint (resolved, ==, PULS_SMART_DEVTYPE_SNT_REALTEK);
    g_assert_cmpuint (ctx2.call_count, ==, 1);
    g_assert_cmpint (ctx2.called_types[0], ==, PULS_SMART_DEVTYPE_SNT_REALTEK);

    /* 8. All candidates fail -> falls back to initial stub rather than losing error JSON */
    MockUsbProbeCtx ctx3 = {
        .winning_type = PULS_SMART_DEVTYPE_AUTO,
        .success_json = NULL,
        .failure_json = unknown_bridge_json,
    };
    resolved = PULS_SMART_DEVTYPE_SAT;
    g_autofree gchar *fallback_json = puls_smart_resolve_usb_bridge_json (
        "/dev/sdd", NULL, NULL, unknown_bridge_json, mock_usb_probe_fn, &ctx3, &resolved, &err);
    g_assert_no_error (err);
    g_assert_cmpstr (fallback_json, ==, unknown_bridge_json);
    g_assert_cmpint (resolved, ==, PULS_SMART_DEVTYPE_AUTO);
    g_assert_cmpuint (ctx3.call_count, ==, 4);
}

static void
test_parser_exit_status_bitmask (void)
{
    /* 1. Bitmask decoding across bits 0..6 and composite code 68 (64 | 4) */
    PulsSmartctlExitInfo info;

    puls_smartctl_decode_exit_status (-1, &info);
    g_assert_cmpint (info.raw_status, ==, -1);
    g_assert_cmpuint (info.mask, ==, 0);
    g_assert_false (info.is_fatal);

    puls_smartctl_decode_exit_status (0, &info);
    g_assert_cmpint (info.raw_status, ==, 0);
    g_assert_false (info.is_fatal);

    puls_smartctl_decode_exit_status (1, &info);
    g_assert_true (info.has_cmdline_error);
    g_assert_false (info.has_open_failed);
    g_assert_true (info.is_fatal);

    puls_smartctl_decode_exit_status (2, &info);
    g_assert_true (info.has_open_failed);
    g_assert_true (info.is_fatal);

    puls_smartctl_decode_exit_status (68, &info); /* 64 (self-test errors) | 4 (checksum error) */
    g_assert_cmpuint (info.mask, ==, (PULS_SMARTCTL_EXIT_SELFTEST_ERR | PULS_SMARTCTL_EXIT_CHECKSUM));
    g_assert_false (info.has_cmdline_error);
    g_assert_false (info.has_open_failed);
    g_assert_true (info.has_checksum_error);
    g_assert_false (info.has_disk_failing);
    g_assert_false (info.has_prefail_warn);
    g_assert_false (info.has_error_log);
    g_assert_true (info.has_selftest_error);
    g_assert_false (info.is_fatal);

    /* Exit codes 8, 16, 32, 64, 68 are never fatal */
    g_assert_true (puls_smartctl_exit_status_is_fatal (1));
    g_assert_true (puls_smartctl_exit_status_is_fatal (2));
    g_assert_true (puls_smartctl_exit_status_is_fatal (3));
    g_assert_false (puls_smartctl_exit_status_is_fatal (4));
    g_assert_false (puls_smartctl_exit_status_is_fatal (8));
    g_assert_false (puls_smartctl_exit_status_is_fatal (16));
    g_assert_false (puls_smartctl_exit_status_is_fatal (32));
    g_assert_false (puls_smartctl_exit_status_is_fatal (64));
    g_assert_false (puls_smartctl_exit_status_is_fatal (68));

    g_autofree gchar *fmt0 = puls_smartctl_format_exit_status (0);
    g_assert_cmpstr (fmt0, ==, "OK (0)");
    g_autofree gchar *fmt_neg = puls_smartctl_format_exit_status (-1);
    g_assert_cmpstr (fmt_neg, ==, "Unknown");
    g_autofree gchar *fmt68 = puls_smartctl_format_exit_status (68);
    g_assert_cmpstr (fmt68, ==, "Checksum/command error, Self-test errors (68)");

    /* 2. Parsing complete SATA SMART JSON when smartctl returns exit code 68 */
    const gchar *exit68_sata_json =
        "{"
        "  \"json_format_version\": [1, 0],"
        "  \"smartctl\": { \"exit_status\": 68 },"
        "  \"device\": { \"name\": \"/dev/sdb\", \"protocol\": \"ATA\" },"
        "  \"model_name\": \"ST4000VN008-2DR166\","
        "  \"serial_number\": \"ZGY68TEST\","
        "  \"firmware_version\": \"SC60\","
        "  \"user_capacity\": { \"bytes\": 4000787030016 },"
        "  \"rotation_rate\": 5900,"
        "  \"smart_status\": { \"passed\": true },"
        "  \"temperature\": { \"current\": 37 },"
        "  \"power_on_time\": { \"hours\": 14200 },"
        "  \"power_cycle_count\": 210,"
        "  \"ata_smart_attributes\": {"
        "    \"table\": [{"
        "      \"id\": 197, \"name\": \"Current_Pending_Sector\","
        "      \"value\": 100, \"worst\": 100, \"thresh\": 0,"
        "      \"raw\": { \"value\": 0, \"string\": \"0\" }"
        "    }]"
        "  },"
        "  \"ata_smart_error_log\": { \"summary\": { \"count\": 2 } }"
        "}";
    g_assert_true (puls_smart_json_has_device_data (exit68_sata_json));
    g_assert_cmpint (puls_smart_parser_extract_exit_status (exit68_sata_json), ==, 68);

    GError *err = NULL;
    g_autoptr(PulsSmartData) data68 = puls_smart_parser_parse_json (exit68_sata_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data68);
    g_assert_cmpstr (puls_smart_data_get_model_name (data68), ==, "ST4000VN008-2DR166");
    g_assert_cmpstr (puls_smart_data_get_serial_number (data68), ==, "ZGY68TEST");
    g_assert_cmpint (puls_smart_data_get_temperature (data68), ==, 37);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (data68), ==, 14200);
    g_assert_cmpuint (puls_smart_data_get_error_count_total (data68), ==, 2);
    g_assert_cmpint (puls_smart_data_get_smartctl_exit_status (data68), ==, 68);
    g_assert_cmpint (puls_smart_data_get_health (data68), ==, PULS_HEALTH_GOOD);

    /* 3. Exit code 8 (disk failing) marks health BAD even when smart_status is omitted */
    const gchar *exit8_json =
        "{"
        "  \"smartctl\": { \"exit_status\": 8 },"
        "  \"device\": { \"name\": \"/dev/sdc\", \"protocol\": \"ATA\" },"
        "  \"model_name\": \"FAILING_HDD_8\","
        "  \"serial_number\": \"FAIL8\","
        "  \"temperature\": { \"current\": 49 }"
        "}";
    g_assert_true (puls_smart_json_has_device_data (exit8_json));
    g_autoptr(PulsSmartData) data8 = puls_smart_parser_parse_json (exit8_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data8);
    g_assert_cmpint (puls_smart_data_get_health (data8), ==, PULS_HEALTH_BAD);
    g_assert_true (puls_smart_data_get_smart_enabled (data8));
    g_assert_cmpint (puls_smart_data_get_smartctl_exit_status (data8), ==, 8);

    /* 4. Exit code 16 (pre-fail warning) upgrades GOOD to CAUTION; 32/64 preserve full parse */
    const gchar *exit16_json =
        "{"
        "  \"smartctl\": { \"exit_status\": 16 },"
        "  \"model_name\": \"WARN_SSD_16\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"temperature\": { \"current\": 43 }"
        "}";
    g_autoptr(PulsSmartData) data16 = puls_smart_parser_parse_json (exit16_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data16);
    g_assert_cmpint (puls_smart_data_get_health (data16), ==, PULS_HEALTH_CAUTION);
    g_assert_cmpint (puls_smart_data_get_smartctl_exit_status (data16), ==, 16);

    const gchar *exit32_nvme_json =
        "{"
        "  \"smartctl\": { \"exit_status\": 32 },"
        "  \"model_name\": \"NVME_ERR_LOG_32\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"nvme_smart_health_information_log\": {"
        "    \"critical_warning\": 0, \"temperature\": 40,"
        "    \"available_spare\": 100, \"available_spare_threshold\": 10,"
        "    \"percentage_used\": 3, \"power_on_hours\": 900"
        "  }"
        "}";
    g_autoptr(PulsSmartData) data32 = puls_smart_parser_parse_json (exit32_nvme_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data32);
    g_assert_cmpint (puls_smart_data_get_smartctl_exit_status (data32), ==, 32);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (data32), ==, 900);
    g_assert_cmpint (puls_smart_data_get_temperature (data32), ==, 40);
}

static void
test_parser_schema_validation_and_recovery (void)
{
    /* 1. Standard fixtures pass schema validation cleanly with 0 anomalies */
    g_autofree gchar *nvme_json = load_fixture ("nvme-samsung-980.json");
    guint warnings = 999;
    GError *err = NULL;
    g_assert_true (puls_smart_parser_validate_schema (nvme_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 0);

    /* 2. Malformed sub-objects are safely contained without crashing or losing valid sections */
    const gchar *corrupted_sections_json =
        "{"
        "  \"json_format_version\": \"invalid-version\","
        "  \"smartctl\": { \"exit_status\": 0 },"
        "  \"device\": \"/dev/sde-scalar-instead-of-object\","
        "  \"model_name\": \"CORRUPT_CONTAINED_SSD\","
        "  \"serial_number\": \"SC000999\","
        "  \"firmware_version\": \"FW2.1\","
        "  \"user_capacity\": { \"bytes\": -42 },"
        "  \"logical_block_size\": 512,"
        "  \"physical_block_size\": 4096,"
        "  \"form_factor\": [1, 2, 3],"
        "  \"ata_version\": 12345,"
        "  \"interface_speed\": { \"current\": null, \"max\": \"6Gb/s\" },"
        "  \"smart_status\": { \"passed\": \"not-a-boolean\" },"
        "  \"temperature\": { \"current\": \"NaN\" },"
        "  \"power_on_time\": \"1200h\","
        "  \"power_cycle_count\": -9,"
        "  \"nvme_smart_health_information_log\": [\"malformed\"],"
        "  \"current_testing\": [],"
        "  \"ata_cache\": \"bad\","
        "  \"ata_smart_error_log\": { \"summary\": 99 },"
        "  \"ata_smart_attributes\": {"
        "    \"table\": ["
        "      null,"
        "      \"broken-row\","
        "      42,"
        "      { \"id\": 5, \"name\": \"Reallocated_Sector_Ct\", \"value\": 100, \"worst\": 100, \"thresh\": 10, \"raw\": \"invalid-raw-obj\" },"
        "      { \"id\": 194, \"name\": \"Temperature_Celsius\", \"value\": 64, \"worst\": 50, \"thresh\": 0, \"raw\": { \"value\": 36, \"string\": \"36\" } }"
        "    ]"
        "  }"
        "}";

    g_assert_true (puls_smart_parser_validate_schema (corrupted_sections_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, >=, 8);

    gboolean recovered = TRUE;
    guint parse_warnings = 0;
    g_autoptr(PulsSmartData) contained = puls_smart_parser_parse_json_with_recovery (
        corrupted_sections_json, &recovered, &parse_warnings, &err);
    g_assert_no_error (err);
    g_assert_nonnull (contained);
    g_assert_false (recovered);
    g_assert_cmpuint (parse_warnings, ==, warnings);

    g_assert_cmpstr (puls_smart_data_get_model_name (contained), ==, "CORRUPT_CONTAINED_SSD");
    g_assert_cmpstr (puls_smart_data_get_serial_number (contained), ==, "SC000999");
    g_assert_cmpstr (puls_smart_data_get_firmware_version (contained), ==, "FW2.1");
    g_assert_cmpuint (puls_smart_data_get_logical_sector_size (contained), ==, 512);
    g_assert_cmpuint (puls_smart_data_get_physical_sector_size (contained), ==, 4096);
    /* Corrupt negative power_cycle_count & user_capacity must not underflow */
    g_assert_cmpuint (puls_smart_data_get_power_cycle_count (contained), ==, 0);
    g_assert_cmpuint (puls_smart_data_get_capacity_bytes (contained), ==, 0);
    /* Corrupt boolean in smart_status leaves health unknown rather than crashing or false BAD */
    g_assert_cmpint (puls_smart_data_get_health (contained), ==, PULS_HEALTH_UNKNOWN);

    /* Only the 2 valid ATA rows from the 5-element table should be retained */
    GArray *attrs = puls_smart_data_get_ata_attributes (contained);
    g_assert_nonnull (attrs);
    g_assert_cmpuint (attrs->len, ==, 2);
    PulsSmartAttribute *row0 = &g_array_index (attrs, PulsSmartAttribute, 0);
    PulsSmartAttribute *row1 = &g_array_index (attrs, PulsSmartAttribute, 1);
    g_assert_cmpuint (row0->id, ==, 5);
    g_assert_cmpstr (row0->raw_string, ==, "invalid-raw-obj");
    g_assert_cmpuint (row1->id, ==, 194);
    g_assert_cmpuint (row1->raw_value, ==, 36);

    /* 3. Truncated JSON recovery preserves intact prefix fields cleanly */
    const gchar *truncated_smart =
        "{"
        "  \"json_format_version\": [1, 0],"
        "  \"device\": { \"name\": \"/dev/sdb\", \"protocol\": \"ATA\" },"
        "  \"model_name\": \"TRUNCATED_VALID_PREFIX\","
        "  \"serial_number\": \"TRUNC123\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"temperature\": { \"current\": 44 },"
        "  \"power_on_time\": { \"hours\": 3100 },"
        "  \"ata_smart_attributes\": {"
        "    \"table\": ["
        "      { \"id\": 5, \"name\": \"Reallocated_Sector_Ct\", \"value\": 100, \"worst\": 100, \"thresh\": 10, \"raw\": { \"value\": 0 } },"
        "      { \"id\": 9, \"name\": \"Power_On_Ho";

    g_autofree gchar *repaired = puls_smart_parser_recover_json_string (truncated_smart);
    g_assert_nonnull (repaired);
    g_assert_true (puls_smart_json_has_device_data (truncated_smart));

    recovered = FALSE;
    g_autoptr(PulsSmartData) trunc_data = puls_smart_parser_parse_json_with_recovery (
        truncated_smart, &recovered, &parse_warnings, &err);
    g_assert_no_error (err);
    g_assert_nonnull (trunc_data);
    g_assert_true (recovered);
    g_assert_cmpstr (puls_smart_data_get_model_name (trunc_data), ==, "TRUNCATED_VALID_PREFIX");
    g_assert_cmpstr (puls_smart_data_get_serial_number (trunc_data), ==, "TRUNC123");
    g_assert_cmpint (puls_smart_data_get_health (trunc_data), ==, PULS_HEALTH_GOOD);
    g_assert_cmpint (puls_smart_data_get_temperature (trunc_data), ==, 44);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (trunc_data), ==, 3100);
    g_assert_cmpuint (puls_smart_data_get_ata_attributes (trunc_data)->len, ==, 1);

    /* 4. Leading/trailing driver warning noise around JSON is stripped automatically */
    const gchar *noisy_wrapped_json =
        "Warning: ATA pass-through returned partial log page\n"
        "{\"model_name\":\"NOISY_WRAP_SSD\",\"smart_status\":{\"passed\":true},\"temperature\":{\"current\":35}}\n"
        "smartctl exit complete.\n";
    recovered = FALSE;
    g_autoptr(PulsSmartData) noisy_data = puls_smart_parser_parse_json_with_recovery (
        noisy_wrapped_json, &recovered, NULL, &err);
    g_assert_no_error (err);
    g_assert_nonnull (noisy_data);
    g_assert_true (recovered);
    g_assert_cmpstr (puls_smart_data_get_model_name (noisy_data), ==, "NOISY_WRAP_SSD");
    g_assert_cmpint (puls_smart_data_get_temperature (noisy_data), ==, 35);

    /* 5. Nested array truncation closes valid object cleanly, while empty/invalid JSON fails */
    g_autofree gchar *array_repaired = puls_smart_parser_recover_json_string ("{\"a\": [1, 2, {");
    g_assert_nonnull (array_repaired);
    g_assert_true (puls_smart_parser_validate_schema (array_repaired, NULL, &err));
    g_assert_no_error (err);
    g_assert_nonnull (strstr (array_repaired, "[1, 2"));

    static const gchar * const unrecoverable[] = {
        "",
        "totally corrupted text",
        "{ bad_syntax: 123",
        "[1, 2, 3]",
        "{\"model_name\":",
        "{\"a\": [{\"bad\":",
        NULL
    };
    for (gsize i = 0; unrecoverable[i] != NULL; i++) {
        g_assert_null (puls_smart_parser_recover_json_string (unrecoverable[i]));
        g_autoptr(PulsSmartData) bad = puls_smart_parser_parse_json (unrecoverable[i], &err);
        g_assert_null (bad);
        g_assert_nonnull (err);
        g_clear_error (&err);
    }
}

static void
test_parser_ata_identification (void)
{
    /* 1. Full reference ATA/SATA identification payload */
    const gchar *ref_ata_json =
        "{"
        "  \"json_format_version\": [1, 0],"
        "  \"smartctl\": { \"version\": [7, 3], \"exit_status\": 0 },"
        "  \"device\": { \"name\": \"/dev/sda\", \"type\": \"ata\", \"protocol\": \"ATA\" },"
        "  \"model_name\": \"Samsung SSD 870 EVO 1TB\","
        "  \"serial_number\": \"S626NF0R987654\","
        "  \"firmware_version\": \"SVT02B6Q\","
        "  \"ata_version\": { \"string\": \"ACS-4 T13/BSR INCITS 529 revision 5\" },"
        "  \"sata_version\": { \"string\": \"SATA 3.2, 6.0 Gb/s (current: 6.0 Gb/s)\" },"
        "  \"interface_speed\": {"
        "    \"max\": { \"string\": \"6.0 Gb/s\" },"
        "    \"current\": { \"string\": \"6.0 Gb/s\" }"
        "  },"
        "  \"user_capacity\": { \"bytes\": 1000204886016 },"
        "  \"logical_block_size\": 512,"
        "  \"physical_block_size\": 512,"
        "  \"rotation_rate\": 0,"
        "  \"smart_support\": { \"available\": true, \"enabled\": true },"
        "  \"smart_status\": { \"passed\": true },"
        "  \"write_cache\": { \"enabled\": true },"
        "  \"sata_ncq\": { \"supported\": true, \"queue_depth\": 32 },"
        "  \"ata_security\": {"
        "    \"state\": 41,"
        "    \"string\": \"Supported, NOT ENABLED, frozen\","
        "    \"enabled\": false,"
        "    \"frozen\": true"
        "  },"
        "  \"trim\": { \"supported\": true },"
        "  \"temperature\": { \"current\": 33 }"
        "}";

    guint warnings = 99;
    GError *err = NULL;
    g_assert_true (puls_smart_parser_validate_schema (ref_ata_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 0);

    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (ref_ata_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_standard (data), ==, "ACS-4 T13/BSR INCITS 529 revision 5");
    g_assert_cmpstr (puls_smart_data_get_protocol_version (data), ==, "SATA 3.2, 6.0 Gb/s (current: 6.0 Gb/s)");
    g_assert_cmpstr (puls_smart_data_get_interface_type (data), ==, "SATA 6.0 Gb/s");
    g_assert_cmpstr (puls_smart_data_get_transfer_mode (data), ==, "SATA/600 | SATA/600");
    g_assert_true (puls_smart_data_get_smart_available (data));
    g_assert_true (puls_smart_data_get_smart_enabled (data));
    g_assert_true (puls_smart_data_get_supports_write_cache (data));
    g_assert_cmpint (puls_smart_data_get_write_cache_state (data), ==, 1);
    g_assert_true (puls_smart_data_get_supports_ncq (data));
    g_assert_cmpint (puls_smart_data_get_ncq_queue_depth (data), ==, 32);
    g_assert_true (puls_smart_data_get_ata_security_supported (data));
    g_assert_false (puls_smart_data_get_ata_security_enabled (data));
    g_assert_false (puls_smart_data_get_ata_security_locked (data));
    g_assert_true (puls_smart_data_get_ata_security_frozen (data));
    g_assert_cmpstr (puls_smart_data_get_ata_security_state_str (data), ==, "Supported, NOT ENABLED, frozen");

    /* 2. Disabled SMART/write cache, locked security, and sata_version-only transport derivation */
    const gchar *locked_ata_json =
        "{"
        "  \"device\": { \"name\": \"/dev/sdb\", \"protocol\": \"ATA\" },"
        "  \"model_name\": \"WDC WD20EZBX\","
        "  \"sata_version\": { \"string\": \"SATA 3.2, 6.0 Gb/s (current: 6.0 Gb/s)\" },"
        "  \"smart_support\": { \"available\": true, \"enabled\": false },"
        "  \"smart_status\": { \"passed\": true },"
        "  \"write_cache\": { \"enabled\": false },"
        "  \"sata_ncq\": { \"queue_depth\": 32 },"
        "  \"ata_security\": {"
        "    \"string\": \"Supported, Enabled, Locked\""
        "  }"
        "}";

    g_autoptr(PulsSmartData) locked_data = puls_smart_parser_parse_json (locked_ata_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (locked_data);

    g_assert_cmpstr (puls_smart_data_get_standard (locked_data), ==, "SATA 3.2, 6.0 Gb/s (current: 6.0 Gb/s)");
    g_assert_cmpstr (puls_smart_data_get_protocol_version (locked_data), ==, "SATA 3.2, 6.0 Gb/s (current: 6.0 Gb/s)");
    g_assert_cmpstr (puls_smart_data_get_interface_type (locked_data), ==, "SATA 6.0 Gb/s");
    g_assert_cmpstr (puls_smart_data_get_transfer_mode (locked_data), ==, "SATA/600");
    g_assert_true (puls_smart_data_get_smart_available (locked_data));
    g_assert_false (puls_smart_data_get_smart_enabled (locked_data));
    g_assert_false (puls_smart_data_get_supports_write_cache (locked_data));
    g_assert_cmpint (puls_smart_data_get_write_cache_state (locked_data), ==, 0);
    g_assert_true (puls_smart_data_get_supports_ncq (locked_data));
    g_assert_cmpint (puls_smart_data_get_ncq_queue_depth (locked_data), ==, 32);
    g_assert_true (puls_smart_data_get_ata_security_supported (locked_data));
    g_assert_true (puls_smart_data_get_ata_security_enabled (locked_data));
    g_assert_true (puls_smart_data_get_ata_security_locked (locked_data));
    g_assert_false (puls_smart_data_get_ata_security_frozen (locked_data));
    g_assert_cmpstr (puls_smart_data_get_ata_security_state_str (locked_data), ==, "Supported, Enabled, Locked");

    /* 3. Bitmask-only ata_security state (word 128: 0x0F = supported|enabled|locked|frozen) */
    const gchar *bits_only_json =
        "{"
        "  \"model_name\": \"SEC_BITS_TEST\","
        "  \"ata_security\": { \"state\": 15 }"
        "}";
    g_autoptr(PulsSmartData) bits_data = puls_smart_parser_parse_json (bits_only_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (bits_data);
    g_assert_true (puls_smart_data_get_ata_security_supported (bits_data));
    g_assert_true (puls_smart_data_get_ata_security_enabled (bits_data));
    g_assert_true (puls_smart_data_get_ata_security_locked (bits_data));
    g_assert_true (puls_smart_data_get_ata_security_frozen (bits_data));
    g_assert_cmpstr (puls_smart_data_get_ata_security_state_str (bits_data), ==, "Supported, Enabled, Locked, Frozen");

    /* 4. Malformed ATA identification sub-objects are safely contained */
    const gchar *bad_ata_json =
        "{"
        "  \"model_name\": \"BAD_ATA_SUBOBJS\","
        "  \"smart_support\": \"invalid\","
        "  \"write_cache\": 123,"
        "  \"sata_ncq\": null,"
        "  \"ata_security\": [1, 2]"
        "}";
    g_assert_true (puls_smart_parser_validate_schema (bad_ata_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 4);
    g_autoptr(PulsSmartData) bad_data = puls_smart_parser_parse_json (bad_ata_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (bad_data);
    g_assert_cmpstr (puls_smart_data_get_model_name (bad_data), ==, "BAD_ATA_SUBOBJS");
    g_assert_cmpint (puls_smart_data_get_write_cache_state (bad_data), ==, -1);
    g_assert_cmpint (puls_smart_data_get_ncq_queue_depth (bad_data), ==, -1);
    g_assert_null (puls_smart_data_get_ata_security_state_str (bad_data));
}

static void
test_parser_nvme_identification (void)
{
    /* 1. Full reference NVMe 1.4 controller specification payload */
    const gchar *nvme14_json =
        "{"
        "  \"json_format_version\": [1, 0],"
        "  \"smartctl\": { \"version\": [7, 3], \"exit_status\": 0 },"
        "  \"device\": { \"name\": \"/dev/nvme0\", \"type\": \"nvme\", \"protocol\": \"NVMe\" },"
        "  \"model_name\": \"Samsung SSD 980 PRO 1TB\","
        "  \"serial_number\": \"S5GXNF0R123456K\","
        "  \"firmware_version\": \"5B2QGXA7\","
        "  \"nvme_version\": { \"string\": \"1.4\", \"value\": 66560 },"
        "  \"nvme_pci_vendor\": { \"id\": 5197, \"subsystem_id\": 5197 },"
        "  \"nvme_controller_id\": 5,"
        "  \"nvme_ieee_oui_id\": 9528,"
        "  \"nvme_number_of_namespaces\": 1,"
        "  \"nvme_power_states\": ["
        "    { \"id\": 0, \"max_power\": { \"value\": 849, \"scale\": 1, \"units\": \"W\", \"string\": \"8.49 W\" }, \"is_non_operational\": false, \"entry_latency_us\": 0, \"exit_latency_us\": 0 },"
        "    { \"id\": 1, \"max_power\": { \"value\": 448, \"scale\": 1, \"units\": \"W\", \"string\": \"4.48 W\" }, \"is_non_operational\": false, \"entry_latency_us\": 0, \"exit_latency_us\": 0 },"
        "    { \"id\": 2, \"max_power\": { \"value\": 318, \"scale\": 1, \"units\": \"W\", \"string\": \"3.18 W\" }, \"is_non_operational\": false, \"entry_latency_us\": 0, \"exit_latency_us\": 0 },"
        "    { \"id\": 3, \"max_power\": { \"value\": 50, \"scale\": 0, \"units\": \"mW\", \"string\": \"0.050 W\" }, \"is_non_operational\": true, \"entry_latency_us\": 200, \"exit_latency_us\": 1000 },"
        "    { \"id\": 4, \"max_power\": { \"value\": 5, \"scale\": 0, \"units\": \"mW\", \"string\": \"0.005 W\" }, \"is_non_operational\": true, \"entry_latency_us\": 2000, \"exit_latency_us\": 5000 }"
        "  ],"
        "  \"smart_status\": { \"passed\": true }"
        "}";

    guint warnings = 99;
    GError *err = NULL;
    g_assert_true (puls_smart_parser_validate_schema (nvme14_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 0);

    g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json (nvme14_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data);

    g_assert_cmpstr (puls_smart_data_get_standard (data), ==, "NVMe 1.4");
    g_assert_cmpstr (puls_smart_data_get_protocol_version (data), ==, "NVMe 1.4");
    g_assert_cmpuint (puls_smart_data_get_nvme_vendor_id (data), ==, 0x144D);
    g_assert_cmpuint (puls_smart_data_get_nvme_subsystem_vendor_id (data), ==, 0x144D);
    g_assert_cmpuint (puls_smart_data_get_nvme_controller_id (data), ==, 5);
    g_assert_cmpuint (puls_smart_data_get_nvme_ieee_oui_id (data), ==, 0x002538);
    g_assert_cmpuint (puls_smart_data_get_nvme_num_namespaces (data), ==, 1);

    GArray *pstates = puls_smart_data_get_nvme_power_states (data);
    g_assert_nonnull (pstates);
    g_assert_cmpuint (pstates->len, ==, 5);

    PulsNvmePowerState *ps0 = &g_array_index (pstates, PulsNvmePowerState, 0);
    g_assert_cmpuint (ps0->id, ==, 0);
    g_assert_cmpfloat_with_epsilon (ps0->max_power_watts, 8.49, 0.001);
    g_assert_false (ps0->non_operational);
    g_assert_cmpstr (ps0->label, ==, "8.49 W");

    PulsNvmePowerState *ps3 = &g_array_index (pstates, PulsNvmePowerState, 3);
    g_assert_cmpuint (ps3->id, ==, 3);
    g_assert_cmpfloat_with_epsilon (ps3->max_power_watts, 0.050, 0.001);
    g_assert_true (ps3->non_operational);
    g_assert_cmpuint (ps3->entry_latency_us, ==, 200);
    g_assert_cmpuint (ps3->exit_latency_us, ==, 1000);

    /* 2. NVMe 2.0 with hex string OUI, nvme_namespaces array fallback, and enlat/exlat aliases */
    const gchar *nvme20_json =
        "{"
        "  \"model_name\": \"WD_BLACK SN850X\","
        "  \"nvme_version\": { \"string\": \"NVMe 2.0\" },"
        "  \"nvme_pci_vendor\": { \"id\": 5559, \"subsystem_id\": 5559 },"
        "  \"nvme_ieee_oui_id\": \"00:1b:44\","
        "  \"nvme_namespaces\": [{ \"id\": 1 }, { \"id\": 2 }],"
        "  \"nvme_power_states\": ["
        "    { \"id\": 0, \"max_power\": { \"value\": 650, \"scale\": 1 }, \"non_operational\": false, \"enlat\": 10, \"exlat\": 20 },"
        "    { \"id\": 1, \"max_power\": { \"value\": 50, \"units\": \"mW\" }, \"non_op\": true, \"enlat\": 500, \"exlat\": 1500 }"
        "  ]"
        "}";

    g_autoptr(PulsSmartData) data20 = puls_smart_parser_parse_json (nvme20_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (data20);
    g_assert_cmpstr (puls_smart_data_get_standard (data20), ==, "NVMe 2.0");
    g_assert_cmpstr (puls_smart_data_get_protocol_version (data20), ==, "NVMe 2.0");
    g_assert_cmpuint (puls_smart_data_get_nvme_ieee_oui_id (data20), ==, 0x001B44);
    g_assert_cmpuint (puls_smart_data_get_nvme_num_namespaces (data20), ==, 2);

    GArray *ps20 = puls_smart_data_get_nvme_power_states (data20);
    g_assert_cmpuint (ps20->len, ==, 2);
    g_assert_cmpfloat_with_epsilon (g_array_index (ps20, PulsNvmePowerState, 0).max_power_watts, 6.50, 0.001);
    g_assert_cmpuint (g_array_index (ps20, PulsNvmePowerState, 0).entry_latency_us, ==, 10);
    g_assert_cmpuint (g_array_index (ps20, PulsNvmePowerState, 0).exit_latency_us, ==, 20);
    g_assert_cmpfloat_with_epsilon (g_array_index (ps20, PulsNvmePowerState, 1).max_power_watts, 0.050, 0.001);
    g_assert_true (g_array_index (ps20, PulsNvmePowerState, 1).non_operational);

    /* 3. Schema containment on malformed NVMe vendor and power state entries */
    const gchar *bad_nvme_json =
        "{"
        "  \"model_name\": \"BAD_NVME_SUBOBJS\","
        "  \"nvme_pci_vendor\": \"bad\","
        "  \"nvme_ieee_oui_id\": \"not-hex\","
        "  \"nvme_power_states\": [ null, 42, { \"id\": 2, \"max_power\": \"3.5 W\" } ]"
        "}";
    g_assert_true (puls_smart_parser_validate_schema (bad_nvme_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 3);
    g_autoptr(PulsSmartData) bad = puls_smart_parser_parse_json (bad_nvme_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (bad);
    g_assert_cmpuint (puls_smart_data_get_nvme_vendor_id (bad), ==, 0);
    g_assert_cmpuint (puls_smart_data_get_nvme_ieee_oui_id (bad), ==, 0);
    g_assert_cmpuint (puls_smart_data_get_nvme_power_states (bad)->len, ==, 1);
    g_assert_cmpfloat_with_epsilon (
        g_array_index (puls_smart_data_get_nvme_power_states (bad), PulsNvmePowerState, 0).max_power_watts,
        3.5, 0.001);
}

static void
test_parser_scsi_sas_identification (void)
{
    /* 1. Healthy enterprise SAS HDD with vendor/product/revision & synthesized model_name */
    const gchar *sas_hdd_json =
        "{"
        "  \"json_format_version\": [1, 0],"
        "  \"smartctl\": { \"version\": [7, 3], \"exit_status\": 0 },"
        "  \"device\": { \"name\": \"/dev/sdc\", \"type\": \"scsi\", \"protocol\": \"SCSI\" },"
        "  \"vendor\": \"SEAGATE \","
        "  \"product\": \"ST8000NM0075 \","
        "  \"revision\": \"E004\","
        "  \"serial_number\": \"ZA123456\","
        "  \"scsi_version\": \"SPC-4\","
        "  \"scsi_transport_protocol\": { \"name\": \"SAS (SPL-3)\", \"id\": 6 },"
        "  \"user_capacity\": { \"bytes\": 8001563222016 },"
        "  \"logical_block_size\": 512,"
        "  \"rotation_rate\": 7200,"
        "  \"smart_support\": { \"available\": true, \"enabled\": true },"
        "  \"smart_status\": { \"passed\": true },"
        "  \"temperature\": { \"current\": 36 },"
        "  \"scsi_start_stop_cycle_counter\": { \"accumulated_start_stop_cycles\": 48 },"
        "  \"scsi_grown_defect_list\": 0,"
        "  \"scsi_error_counter_log\": {"
        "    \"read\": { \"total_uncorrected_errors\": 0 },"
        "    \"write\": { \"total_uncorrected_errors\": 0 },"
        "    \"verify\": { \"total_uncorrected_errors\": 0 }"
        "  }"
        "}";

    guint warnings = 99;
    GError *err = NULL;
    g_assert_true (puls_smart_parser_validate_schema (sas_hdd_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 0);
    g_assert_true (puls_smart_json_has_device_data (sas_hdd_json));

    g_autoptr(PulsSmartData) hdd = puls_smart_parser_parse_json (sas_hdd_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (hdd);
    g_assert_cmpstr (puls_smart_data_get_vendor (hdd), ==, "SEAGATE");
    g_assert_cmpstr (puls_smart_data_get_scsi_product (hdd), ==, "ST8000NM0075");
    g_assert_cmpstr (puls_smart_data_get_scsi_revision (hdd), ==, "E004");
    g_assert_cmpstr (puls_smart_data_get_model_name (hdd), ==, "SEAGATE ST8000NM0075");
    g_assert_cmpstr (puls_smart_data_get_firmware_version (hdd), ==, "E004");
    g_assert_cmpstr (puls_smart_data_get_serial_number (hdd), ==, "ZA123456");
    g_assert_cmpstr (puls_smart_data_get_standard (hdd), ==, "SPC-4");
    g_assert_cmpstr (puls_smart_data_get_interface_type (hdd), ==, "SAS (SPL-3)");
    g_assert_cmpint (puls_smart_data_get_transport_protocol (hdd), ==, PULS_TRANSPORT_SAS);
    g_assert_cmpint (puls_smart_data_get_drive_type (hdd), ==, PULS_DRIVE_TYPE_SAS_HDD);
    g_assert_cmpint (puls_smart_data_get_health (hdd), ==, PULS_HEALTH_GOOD);
    g_assert_cmpstr (puls_smart_data_get_scsi_health_str (hdd), ==, "OK");
    g_assert_cmpint (puls_smart_data_get_scsi_grown_defect_list (hdd), ==, 0);
    g_assert_cmpuint (puls_smart_data_get_scsi_start_stop_cycles (hdd), ==, 48);
    g_assert_cmpuint (puls_smart_data_get_power_cycle_count (hdd), ==, 48);

    /* 2. Enterprise SAS SSD with endurance indicator >= 90% -> Caution */
    const gchar *sas_ssd_json =
        "{"
        "  \"device\": { \"name\": \"/dev/sdd\", \"type\": \"scsi\", \"protocol\": \"SCSI\" },"
        "  \"vendor\": \"SAMSUNG\","
        "  \"product\": \"MZILT1T9HAJQ\","
        "  \"revision\": \"GXA5\","
        "  \"scsi_serial_number\": \"S49XNA001\","
        "  \"scsi_transport_protocol\": { \"name\": \"SAS\" },"
        "  \"rotation_rate\": 0,"
        "  \"smart_status\": { \"passed\": true },"
        "  \"scsi_percentage_used_endurance_indicator\": 92"
        "}";
    g_autoptr(PulsSmartData) ssd = puls_smart_parser_parse_json (sas_ssd_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (ssd);
    g_assert_cmpstr (puls_smart_data_get_serial_number (ssd), ==, "S49XNA001");
    g_assert_cmpint (puls_smart_data_get_drive_type (ssd), ==, PULS_DRIVE_TYPE_SAS_SSD);
    g_assert_cmpint (puls_smart_data_get_scsi_endurance_used_pct (ssd), ==, 92);
    g_assert_cmpint (puls_smart_data_get_health_percent (ssd), ==, 8);
    g_assert_cmpint (puls_smart_data_get_health (ssd), ==, PULS_HEALTH_CAUTION);
    g_assert_nonnull (strstr (puls_smart_data_get_scsi_health_str (ssd), "92%"));

    /* 3. Degraded SAS HDD with grown defects and uncorrected read errors */
    const gchar *degraded_sas_json =
        "{"
        "  \"device\": { \"name\": \"/dev/sde\", \"protocol\": \"SAS\" },"
        "  \"vendor\": \"HGST\","
        "  \"product\": \"HUH721010AL\","
        "  \"revision\": \"A21D\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"scsi_grown_defect_list\": 7,"
        "  \"scsi_error_counter_log\": {"
        "    \"read\": { \"total_uncorrected_errors\": 3 },"
        "    \"write\": { \"total_uncorrected_errors\": 0 }"
        "  }"
        "}";
    g_autoptr(PulsSmartData) deg = puls_smart_parser_parse_json (degraded_sas_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (deg);
    g_assert_cmpint (puls_smart_data_get_health (deg), ==, PULS_HEALTH_CAUTION);
    g_assert_cmpint (puls_smart_data_get_scsi_grown_defect_list (deg), ==, 7);
    g_assert_cmpuint (puls_smart_data_get_error_count_total (deg), ==, 3);
    g_assert_nonnull (strstr (puls_smart_data_get_scsi_health_str (deg), "3 uncorrected"));

    /* 4. Failing SCSI drive */
    const gchar *fail_scsi_json =
        "{"
        "  \"device\": { \"name\": \"/dev/sdf\", \"protocol\": \"SCSI\" },"
        "  \"vendor\": \"HITACHI\","
        "  \"product\": \"HUS724040ALS\","
        "  \"smart_status\": { \"passed\": false }"
        "}";
    g_autoptr(PulsSmartData) failed = puls_smart_parser_parse_json (fail_scsi_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (failed);
    g_assert_cmpint (puls_smart_data_get_health (failed), ==, PULS_HEALTH_BAD);
    g_assert_cmpstr (puls_smart_data_get_scsi_health_str (failed), ==, "Failed");

    /* 5. Schema containment on malformed SCSI sub-objects */
    const gchar *bad_scsi_json =
        "{"
        "  \"device\": { \"protocol\": \"SCSI\" },"
        "  \"vendor\": \"DELL\","
        "  \"product\": \"ENT_SAS\","
        "  \"scsi_start_stop_cycle_counter\": \"bad\","
        "  \"scsi_error_counter_log\": []"
        "}";
    g_assert_true (puls_smart_parser_validate_schema (bad_scsi_json, &warnings, &err));
    g_assert_no_error (err);
    g_assert_cmpuint (warnings, ==, 2);
    g_autoptr(PulsSmartData) bad = puls_smart_parser_parse_json (bad_scsi_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (bad);
    g_assert_cmpstr (puls_smart_data_get_model_name (bad), ==, "DELL ENT_SAS");
}

static void
test_parser_power_on_normalization (void)
{
    /* 1. Direct unit conversions */
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (12500, "Power_On_Hours", NULL, NULL, PULS_POH_UNIT_HOURS), ==, 12500);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (60000, "Power_On_Minutes", NULL, NULL, PULS_POH_UNIT_HOURS), ==, 1000);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (60000, NULL, NULL, NULL, PULS_POH_UNIT_MINUTES), ==, 1000);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (2400, "Power_On_Half_Hours", NULL, NULL, PULS_POH_UNIT_HOURS), ==, 1200);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (2400, NULL, NULL, NULL, PULS_POH_UNIT_HALF_HOURS), ==, 1200);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (36000, "Power_On_Seconds", NULL, NULL, PULS_POH_UNIT_HOURS), ==, 10);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (42, NULL, NULL, NULL, PULS_POH_UNIT_HUNDRED_HOURS), ==, 4200);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (42, "Power_On_Hours", "42x100h", NULL, PULS_POH_UNIT_HOURS), ==, 4200);
    g_assert_cmpuint (puls_smart_normalize_power_on_hours (G_MAXUINT64, NULL, NULL, NULL, PULS_POH_UNIT_HUNDRED_HOURS), ==, G_MAXUINT64);

    /* 2. Vendor-specific formatted strings & packed high-order bits */
    g_assert_cmpuint (
        puls_smart_normalize_power_on_hours (999999999999ULL, "Power_On_Hours", "1234h+45m+12.345s", NULL, PULS_POH_UNIT_HOURS),
        ==, 1234);
    g_assert_cmpuint (
        puls_smart_normalize_power_on_hours ((500ULL << 32) | 4321ULL, "Power_On_Hours_and_Msec", NULL, NULL, PULS_POH_UNIT_HOURS),
        ==, 4321);
    g_assert_cmpuint (
        puls_smart_normalize_power_on_hours (300000, "Power_On_Hours", NULL, "Maxtor 6Y080L0", PULS_POH_UNIT_HOURS),
        ==, 5000);
    g_assert_cmpuint (puls_smart_normalize_power_cycles ((3ULL << 32) | 999ULL, "755 (0 0)"), ==, 755);
    g_assert_cmpuint (puls_smart_normalize_power_cycles (412, "412"), ==, 412);

    /* 3. power_on_time non-hour units */
    GError *err = NULL;
    g_autoptr(PulsSmartData) pot_min = puls_smart_parser_parse_json (
        "{\"model_name\":\"MIN_DRIVE\",\"power_on_time\":{\"minutes\":18000}}", &err);
    g_assert_no_error (err);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (pot_min), ==, 300);

    g_autoptr(PulsSmartData) pot_half = puls_smart_parser_parse_json (
        "{\"model_name\":\"HALF_DRIVE\",\"power_on_time\":{\"half_hours\":1000}}", &err);
    g_assert_no_error (err);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (pot_half), ==, 500);

    /* 4. End-to-end ATA attribute ID 9 & ID 12 fallback normalization */
    const gchar *vendor_ata_json =
        "{"
        "  \"model_name\": \"VendorMinutesSSD\","
        "  \"smart_status\": { \"passed\": true },"
        "  \"ata_smart_attributes\": {"
        "    \"table\": ["
        "      { \"id\": 9, \"name\": \"Power_On_Minutes\", \"value\": 95, \"worst\": 95, \"thresh\": 0, \"raw\": { \"value\": 90000, \"string\": \"90000\" } },"
        "      { \"id\": 12, \"name\": \"Power_Cycle_Count\", \"value\": 99, \"worst\": 99, \"thresh\": 0, \"raw\": { \"value\": 12884902643, \"string\": \"755 (0 0)\" } }"
        "    ]"
        "  }"
        "}";
    g_autoptr(PulsSmartData) ata = puls_smart_parser_parse_json (vendor_ata_json, &err);
    g_assert_no_error (err);
    g_assert_nonnull (ata);
    g_assert_cmpuint (puls_smart_data_get_power_on_hours (ata), ==, 1500);
    g_assert_cmpuint (puls_smart_data_get_power_cycle_count (ata), ==, 755);
}

static void
test_parser_total_bytes_normalizer (void)
{
    /* 1. Exact NVMe Data Units conversion: 1,000,000 Data Units = 512 GB (512,000,000,000 B) */
    g_assert_cmpuint (puls_smart_nvme_data_units_to_bytes (1000000ULL), ==, 512000000000ULL);
    g_assert_cmpuint (puls_smart_nvme_data_units_to_bytes (0ULL), ==, 0ULL);
    g_assert_cmpuint (puls_smart_nvme_data_units_to_bytes (G_MAXUINT64), ==, G_MAXUINT64);

    GError *err = NULL;
    const gchar *nvme_1m_json =
        "{"
        "  \"model_name\": \"NVME_1M_DU\","
        "  \"nvme_smart_health_information_log\": {"
        "    \"data_units_written\": 1000000,"
        "    \"data_units_read\": 2000000,"
        "    \"available_spare\": 100,"
        "    \"available_spare_threshold\": 10"
        "  }"
        "}";
    g_autoptr(PulsSmartData) nvme = puls_smart_parser_parse_json (nvme_1m_json, &err);
    g_assert_no_error (err);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_written (nvme), ==, 512000000000ULL);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_read (nvme), ==, 1024000000000ULL);

    /* 2. ATA fixture LBA 241/242 conversion (Crucial MX500: 45.2 TB written, 38.1 TB read) */
    g_autofree gchar *sata_json = load_fixture ("sata-crucial-mx500.json");
    g_autoptr(PulsSmartData) sata = puls_smart_parser_parse_json (sata_json, &err);
    g_assert_no_error (err);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_written (sata), ==, 88281250000ULL * 512ULL);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_read (sata), ==, 74414062500ULL * 512ULL);

    /* 3. Vendor-specific ATA units & overflow saturation */
    g_assert_cmpuint (puls_smart_ata_lbas_to_bytes (10, 512, "Host_Writes_32MiB", NULL, PULS_DATA_UNIT_LBA_512),
                      ==, 10ULL * 32ULL * 1024ULL * 1024ULL);
    g_assert_cmpuint (puls_smart_ata_lbas_to_bytes (5, 512, "Host_Writes_GiB", NULL, PULS_DATA_UNIT_LBA_512),
                      ==, 5ULL * 1024ULL * 1024ULL * 1024ULL);
    g_assert_cmpuint (puls_smart_ata_lbas_to_bytes (100, 4096, "Total_LBAs_Written", NULL, PULS_DATA_UNIT_LBA_512),
                      ==, 409600ULL);
    g_assert_cmpuint (puls_smart_ata_lbas_to_bytes (G_MAXUINT64, 512, "Total_LBAs_Written", NULL, PULS_DATA_UNIT_LBA_512),
                      ==, G_MAXUINT64);

    /* 4. SCSI gigabytes_processed read/write totals */
    const gchar *scsi_gb_json =
        "{"
        "  \"device\": { \"protocol\": \"SCSI\" },"
        "  \"vendor\": \"SEAGATE\","
        "  \"product\": \"SAS_ENT\","
        "  \"scsi_error_counter_log\": {"
        "    \"read\": { \"gigabytes_processed\": \"12450.5\" },"
        "    \"write\": { \"gigabytes_processed\": \"9812.3\" }"
        "  }"
        "}";
    g_autoptr(PulsSmartData) scsi = puls_smart_parser_parse_json (scsi_gb_json, &err);
    g_assert_no_error (err);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_read (scsi), ==, 12450500000000ULL);
    g_assert_cmpuint (puls_smart_data_get_total_bytes_written (scsi), ==, 9812300000000ULL);
}

typedef struct {
    const gchar      *label;
    const gchar      *fixture_name;   /* non-NULL to load from fixtures */
    const gchar      *inline_json;    /* non-NULL for inline corpus entry */
    gboolean          expect_recover; /* TRUE for truncated/wrapped noise */
    const gchar      *expect_model;
    PulsHealthStatus  expect_health;
    gint              expect_exit;    /* -2 = don't assert */
    guint64           expect_poh;     /* G_MAXUINT64 = don't assert */
    guint64           expect_tbw;     /* G_MAXUINT64 = don't assert */
} CorpusCase;

static void
test_parser_phase5_corpus_integration (void)
{
    static const CorpusCase corpus[] = {
        /* 1–5: Repository fixtures */
        { "fixture-nvme-samsung-980",   "nvme-samsung-980.json",   NULL, FALSE, "Samsung SSD 980 PRO 1TB", PULS_HEALTH_GOOD,    0,  4210, 30964000ULL * 512000ULL },
        { "fixture-sata-crucial-mx500", "sata-crucial-mx500.json", NULL, FALSE, "Crucial_CT500MX500SSD1",  PULS_HEALTH_GOOD,    0, 18450, 88281250000ULL * 512ULL },
        { "fixture-hdd-ironwolf",       "hdd-seagate-ironwolf.json", NULL, FALSE, "ST8000VN004-2M2101",    PULS_HEALTH_GOOD,    0, 25410, G_MAXUINT64 },
        { "fixture-caution-drive",      "caution-drive.json",      NULL, FALSE, "Samsung SSD 970 EVO Plus 500GB", PULS_HEALTH_CAUTION, 0, 15000, G_MAXUINT64 },
        { "fixture-failing-drive",      "failing-drive.json",      NULL, FALSE, "WDC WD10EZEX-00WN4A0",    PULS_HEALTH_BAD,     0, G_MAXUINT64, G_MAXUINT64 },

        /* 6: NVMe 2.0 Gen5 with hex OUI, 2 namespaces, 2M Data Units */
        { "nvme-2.0-gen5", NULL,
          "{\"json_format_version\":[1,0],\"smartctl\":{\"exit_status\":0},"
          "\"device\":{\"name\":\"/dev/nvme1n1\",\"protocol\":\"NVMe\"},"
          "\"model_name\":\"Crucial T700 2TB\",\"nvme_version\":{\"string\":\"2.0\"},"
          "\"nvme_pci_vendor\":{\"id\":4932,\"subsystem_id\":4932},\"nvme_ieee_oui_id\":\"00:a0:75\","
          "\"nvme_number_of_namespaces\":2,\"smart_status\":{\"passed\":true},"
          "\"nvme_power_states\":[{\"id\":0,\"max_power\":{\"value\":1150,\"scale\":1,\"string\":\"11.50 W\"}}],"
          "\"nvme_smart_health_information_log\":{\"temperature\":48,\"available_spare\":100,"
          "\"available_spare_threshold\":10,\"percentage_used\":2,\"data_units_written\":2000000,\"power_on_hours\":120}}",
          FALSE, "Crucial T700 2TB", PULS_HEALTH_GOOD, 0, 120, 1024000000000ULL },

        /* 7: NVMe critical_warning */
        { "nvme-critical-warning", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"NVME_CRIT\","
          "\"smart_status\":{\"passed\":true},"
          "\"nvme_smart_health_information_log\":{\"critical_warning\":4,\"temperature\":65,"
          "\"available_spare\":5,\"available_spare_threshold\":10,\"percentage_used\":98}}",
          FALSE, "NVME_CRIT", PULS_HEALTH_BAD, 0, G_MAXUINT64, G_MAXUINT64 },

        /* 8: NVMe high wear caution */
        { "nvme-high-wear", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"NVME_WORN\","
          "\"smart_status\":{\"passed\":true},"
          "\"nvme_smart_health_information_log\":{\"critical_warning\":0,\"temperature\":42,"
          "\"available_spare\":90,\"available_spare_threshold\":10,\"percentage_used\":95,\"power_on_hours\":19000}}",
          FALSE, "NVME_WORN", PULS_HEALTH_CAUTION, 0, 19000, G_MAXUINT64 },

        /* 9: NVMe standby exit 2 */
        { "nvme-standby-exit2", NULL,
          "{\"smartctl\":{\"exit_status\":2,\"messages\":[{\"string\":\"Device is in STANDBY mode\"}]},"
          "\"model_name\":\"STANDBY_DRIVE\",\"power_mode\":\"STANDBY\"}",
          FALSE, "STANDBY_DRIVE", PULS_HEALTH_UNKNOWN, 2, G_MAXUINT64, G_MAXUINT64 },

        /* 10: SATA SSD full ACS-4 + frozen security + NCQ QD32 */
        { "sata-acs4-frozen", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"device\":{\"name\":\"/dev/sda\",\"protocol\":\"ATA\"},"
          "\"model_name\":\"Samsung 870 EVO\",\"ata_version\":{\"string\":\"ACS-4 rev 5\"},"
          "\"sata_version\":{\"string\":\"SATA 3.2, 6.0 Gb/s\"},\"smart_support\":{\"available\":true,\"enabled\":true},"
          "\"smart_status\":{\"passed\":true},\"write_cache\":{\"enabled\":true},"
          "\"sata_ncq\":{\"supported\":true,\"queue_depth\":32},"
          "\"ata_security\":{\"state\":41,\"string\":\"Supported, NOT ENABLED, frozen\"},"
          "\"power_on_time\":{\"hours\":500}}",
          FALSE, "Samsung 870 EVO", PULS_HEALTH_GOOD, 0, 500, G_MAXUINT64 },

        /* 11: SATA locked + SMART disabled */
        { "sata-locked-disabled", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"LOCKED_SATA\","
          "\"smart_support\":{\"available\":true,\"enabled\":false},\"smart_status\":{\"passed\":true},"
          "\"write_cache\":{\"enabled\":false},\"ata_security\":{\"state\":7}}",
          FALSE, "LOCKED_SATA", PULS_HEALTH_GOOD, 0, G_MAXUINT64, G_MAXUINT64 },

        /* 12: SATA exit code 68 (checksum | self-test error) */
        { "sata-exit-68", NULL,
          "{\"smartctl\":{\"exit_status\":68},\"model_name\":\"EXIT68_HDD\","
          "\"smart_status\":{\"passed\":true},\"power_on_time\":{\"hours\":8800},"
          "\"ata_smart_error_log\":{\"summary\":{\"count\":4}}}",
          FALSE, "EXIT68_HDD", PULS_HEALTH_GOOD, 68, 8800, G_MAXUINT64 },

        /* 13: SATA exit code 8 (DISK FAILING) without smart_status */
        { "sata-exit-8", NULL,
          "{\"smartctl\":{\"exit_status\":8},\"model_name\":\"EXIT8_FAILING\",\"temperature\":{\"current\":52}}",
          FALSE, "EXIT8_FAILING", PULS_HEALTH_BAD, 8, G_MAXUINT64, G_MAXUINT64 },

        /* 14: SATA exit code 16 (pre-fail warning) */
        { "sata-exit-16", NULL,
          "{\"smartctl\":{\"exit_status\":16},\"model_name\":\"EXIT16_WARN\",\"smart_status\":{\"passed\":true}}",
          FALSE, "EXIT16_WARN", PULS_HEALTH_CAUTION, 16, G_MAXUINT64, G_MAXUINT64 },

        /* 15: SATA vendor 32MiB write unit */
        { "sata-32mib-tbw", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"SANDFORCE_SSD\",\"smart_status\":{\"passed\":true},"
          "\"ata_smart_attributes\":{\"table\":["
          "{\"id\":241,\"name\":\"Host_Writes_32MiB\",\"value\":100,\"worst\":100,\"thresh\":0,\"raw\":{\"value\":1000}},"
          "{\"id\":242,\"name\":\"Host_Reads_GiB\",\"value\":100,\"worst\":100,\"thresh\":0,\"raw\":{\"value\":50}}"
          "]}}",
          FALSE, "SANDFORCE_SSD", PULS_HEALTH_GOOD, 0, G_MAXUINT64, 1000ULL * 32ULL * 1024ULL * 1024ULL },

        /* 16: SATA Power_On_Minutes */
        { "sata-poh-minutes", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"MIN_POH_HDD\",\"smart_status\":{\"passed\":true},"
          "\"ata_smart_attributes\":{\"table\":["
          "{\"id\":9,\"name\":\"Power_On_Minutes\",\"value\":90,\"worst\":90,\"thresh\":0,\"raw\":{\"value\":120000}}"
          "]}}",
          FALSE, "MIN_POH_HDD", PULS_HEALTH_GOOD, 0, 2000, G_MAXUINT64 },

        /* 17: SATA Power_On_Hours formatted "1234h+45m+12.345s" */
        { "sata-poh-formatted", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"model_name\":\"FMT_POH_HDD\",\"smart_status\":{\"passed\":true},"
          "\"ata_smart_attributes\":{\"table\":["
          "{\"id\":9,\"name\":\"Power_On_Hours\",\"value\":95,\"worst\":95,\"thresh\":0,\"raw\":{\"value\":999999999,\"string\":\"1234h+45m+12.345s\"}}"
          "]}}",
          FALSE, "FMT_POH_HDD", PULS_HEALTH_GOOD, 0, 1234, G_MAXUINT64 },

        /* 18: SAS enterprise HDD with gigabytes_processed */
        { "sas-enterprise-hdd", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"device\":{\"name\":\"/dev/sdc\",\"protocol\":\"SCSI\"},"
          "\"vendor\":\"SEAGATE\",\"product\":\"ST10000NM0096\",\"revision\":\"E003\","
          "\"scsi_version\":\"SPC-4\",\"scsi_transport_protocol\":{\"name\":\"SAS (SPL-3)\"},"
          "\"rotation_rate\":7200,\"smart_status\":{\"passed\":true},\"scsi_grown_defect_list\":0,"
          "\"scsi_error_counter_log\":{\"read\":{\"gigabytes_processed\":\"500.0\"},\"write\":{\"gigabytes_processed\":\"250.5\"}}}",
          FALSE, "SEAGATE ST10000NM0096", PULS_HEALTH_GOOD, 0, G_MAXUINT64, 250500000000ULL },

        /* 19: SAS enterprise SSD endurance caution */
        { "sas-enterprise-ssd-worn", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"device\":{\"name\":\"/dev/sdd\",\"protocol\":\"SCSI\"},"
          "\"vendor\":\"SAMSUNG\",\"product\":\"MZILT3T8HALS\",\"rotation_rate\":0,"
          "\"smart_status\":{\"passed\":true},\"scsi_percentage_used_endurance_indicator\":93}",
          FALSE, "SAMSUNG MZILT3T8HALS", PULS_HEALTH_CAUTION, 0, G_MAXUINT64, G_MAXUINT64 },

        /* 20: Degraded SAS HDD with grown defects & uncorrected errors */
        { "sas-degraded", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"device\":{\"name\":\"/dev/sde\",\"protocol\":\"SAS\"},"
          "\"vendor\":\"HGST\",\"product\":\"HUH721212AL\",\"smart_status\":{\"passed\":true},"
          "\"scsi_grown_defect_list\":4,\"scsi_error_counter_log\":{\"read\":{\"total_uncorrected_errors\":2}}}",
          FALSE, "HGST HUH721212AL", PULS_HEALTH_CAUTION, 0, G_MAXUINT64, G_MAXUINT64 },

        /* 21: USB-NVMe enclosure sntasmedia response */
        { "usb-nvme-sntasmedia", NULL,
          "{\"smartctl\":{\"exit_status\":0},\"device\":{\"name\":\"/dev/sdf\",\"type\":\"sntasmedia\",\"protocol\":\"NVMe\"},"
          "\"model_name\":\"USB_SN770\",\"smart_status\":{\"passed\":true},"
          "\"nvme_smart_health_information_log\":{\"temperature\":39,\"available_spare\":100,"
          "\"available_spare_threshold\":10,\"percentage_used\":0,\"data_units_written\":1000000,\"power_on_hours\":320}}",
          FALSE, "USB_SN770", PULS_HEALTH_GOOD, 0, 320, 512000000000ULL },

        /* 22: Truncated SATA JSON recovered cleanly */
        { "truncated-sata", NULL,
          "{\"model_name\":\"TRUNC_CORPUS\",\"smart_status\":{\"passed\":true},"
          "\"power_on_time\":{\"hours\":444},\"ata_smart_attributes\":{\"table\":[{\"id\":5,\"name\":\"Reall",
          TRUE, "TRUNC_CORPUS", PULS_HEALTH_GOOD, -2, 444, G_MAXUINT64 },

        /* 23: Warning-wrapped JSON with malformed temperature sub-object */
        { "noisy-malformed-subobj", NULL,
          "Warning: USB bridge quirk applied\n"
          "{\"model_name\":\"NOISY_CORPUS\",\"smart_status\":{\"passed\":true},"
          "\"temperature\":\"bad\",\"ata_smart_attributes\":{\"table\":[null,"
          "{\"id\":9,\"name\":\"Power_On_Hours\",\"value\":99,\"worst\":99,\"thresh\":0,\"raw\":{\"value\":777}}]}}\n"
          "Done.\n",
          TRUE, "NOISY_CORPUS", PULS_HEALTH_GOOD, -2, 777, G_MAXUINT64 },
    };

    g_assert_cmpuint (G_N_ELEMENTS (corpus), >=, 20);

    for (gsize i = 0; i < G_N_ELEMENTS (corpus); i++) {
        const CorpusCase *tc = &corpus[i];
        g_autofree gchar *loaded = NULL;
        const gchar *json = tc->inline_json;
        if (tc->fixture_name != NULL) {
            loaded = load_fixture (tc->fixture_name);
            json = loaded;
        }
        g_assert_nonnull (json);

        GError *err = NULL;
        if (!tc->expect_recover) {
            g_assert_true (puls_smart_parser_validate_schema (json, NULL, &err));
            g_assert_no_error (err);
        }

        gboolean recovered = FALSE;
        g_autoptr(PulsSmartData) data = puls_smart_parser_parse_json_with_recovery (
            json, &recovered, NULL, &err);
        g_assert_no_error (err);
        g_assert_nonnull (data);
        g_assert_cmpint (recovered, ==, tc->expect_recover);
        g_assert_cmpstr (puls_smart_data_get_model_name (data), ==, tc->expect_model);
        g_assert_cmpint (puls_smart_data_get_health (data), ==, tc->expect_health);

        if (tc->expect_exit != -2)
            g_assert_cmpint (puls_smart_data_get_smartctl_exit_status (data), ==, tc->expect_exit);
        if (tc->expect_poh != G_MAXUINT64)
            g_assert_cmpuint (puls_smart_data_get_power_on_hours (data), ==, tc->expect_poh);
        if (tc->expect_tbw != G_MAXUINT64)
            g_assert_cmpuint (puls_smart_data_get_total_bytes_written (data), ==, tc->expect_tbw);
    }
}

int
main (int argc, char **argv)
{
    g_test_init (&argc, &argv, NULL);
    g_resources_register (puls_diskinfo_get_resource ());

    g_test_add_func ("/parser/nvme-samsung-980", test_parser_nvme_samsung);
    g_test_add_func ("/parser/sata-crucial-mx500", test_parser_sata_crucial);
    g_test_add_func ("/parser/hdd-seagate-ironwolf", test_parser_hdd_seagate);
    g_test_add_func ("/parser/caution-drive", test_parser_caution_drive);
    g_test_add_func ("/parser/failing-drive", test_parser_failing_drive);
    g_test_add_func ("/parser/invalid-json", test_parser_invalid_json);
    g_test_add_func ("/parser/usb-bridge-resolver", test_parser_usb_bridge_resolver);
    g_test_add_func ("/parser/exit-status-bitmask", test_parser_exit_status_bitmask);
    g_test_add_func ("/parser/schema-validation-and-recovery", test_parser_schema_validation_and_recovery);
    g_test_add_func ("/parser/ata-identification", test_parser_ata_identification);
    g_test_add_func ("/parser/nvme-identification", test_parser_nvme_identification);
    g_test_add_func ("/parser/scsi-sas-identification", test_parser_scsi_sas_identification);
    g_test_add_func ("/parser/power-on-normalization", test_parser_power_on_normalization);
    g_test_add_func ("/parser/total-bytes-normalizer", test_parser_total_bytes_normalizer);
    g_test_add_func ("/parser/phase5-corpus-integration", test_parser_phase5_corpus_integration);

    return g_test_run ();
}
