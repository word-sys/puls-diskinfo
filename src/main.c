/*
 * main.c
 *
 * Entry point for PULS DiskInfo.
 *
 * Copyright (C) 2026 Barın Güzeldemirci <baringuzeldemir@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "puls-application.h"
#include "puls-disk-manager.h"
#include "puls-mock-data.h"
#include "puls-smart-data.h"
#include "puls-utils.h"

#include <locale.h>
#include <adwaita.h>
#include <json-glib/json-glib.h>

#ifndef PULS_VERSION
#define PULS_VERSION "1.1.6"
#endif

static gboolean opt_version = FALSE;
static gboolean opt_headless = FALSE;
static gboolean opt_json = FALSE;
static gboolean opt_mock = FALSE;

static const GOptionEntry cli_entries[] = {
    { "version", 'v', 0, G_OPTION_ARG_NONE, &opt_version, "Show application version", NULL },
    { "headless", 0, 0, G_OPTION_ARG_NONE, &opt_headless, "Run disk scan in headless terminal mode", NULL },
    { "json", 0, 0, G_OPTION_ARG_NONE, &opt_json, "Output scan result as JSON", NULL },
    { "mock-disk", 'm', 0, G_OPTION_ARG_NONE, &opt_mock, "Simulate mock storage devices", NULL },
    { NULL }
};

static int
run_headless_scan (gboolean json_output)
{
    PULS_LOG_DEBUG ("Initializing headless storage scan (mock=%d, json=%d)", opt_mock, json_output);

    g_autoptr(PulsDiskManager) manager = puls_disk_manager_new ();
    puls_disk_manager_scan (manager);

    GList *devices = puls_disk_manager_get_devices (manager);
    guint count = g_list_length (devices);

    PULS_LOG_INFO ("Scan completed: discovered %u storage device(s)", count);

    if (json_output) {
        g_autoptr(JsonBuilder) builder = json_builder_new ();
        json_builder_begin_object (builder);
        json_builder_set_member_name (builder, "version");
        json_builder_add_string_value (builder, PULS_VERSION);
        json_builder_set_member_name (builder, "device_count");
        json_builder_add_int_value (builder, (gint64)count);
        json_builder_set_member_name (builder, "devices");
        json_builder_begin_array (builder);

        for (GList *l = devices; l != NULL; l = l->next) {
            const gchar *path = l->data;
            PulsSmartData *data = puls_disk_manager_get_smart_data (manager, path);
            if (!data)
                continue;

            json_builder_begin_object (builder);
            json_builder_set_member_name (builder, "device_path");
            json_builder_add_string_value (builder, path);
            const gchar *ctrl_path = puls_smart_data_get_controller_path (data);
            if (ctrl_path != NULL) {
                json_builder_set_member_name (builder, "controller_path");
                json_builder_add_string_value (builder, ctrl_path);
                json_builder_set_member_name (builder, "nvme_nsid");
                json_builder_add_int_value (builder, (gint64)puls_smart_data_get_nvme_nsid (data));
            }
            const gchar *sg_path = puls_smart_data_get_scsi_generic_path (data);
            if (sg_path != NULL) {
                json_builder_set_member_name (builder, "scsi_generic_path");
                json_builder_add_string_value (builder, sg_path);
            }
            const gchar *raid_status = puls_smart_data_get_raid_member_status (data);
            if (raid_status != NULL) {
                const gchar *raid_arr = puls_smart_data_get_raid_array_path (data);
                const gchar *raid_lvl = puls_smart_data_get_raid_level (data);
                if (raid_arr != NULL) {
                    json_builder_set_member_name (builder, "raid_array_path");
                    json_builder_add_string_value (builder, raid_arr);
                }
                if (raid_lvl != NULL) {
                    json_builder_set_member_name (builder, "raid_level");
                    json_builder_add_string_value (builder, raid_lvl);
                }
                json_builder_set_member_name (builder, "raid_member_status");
                json_builder_add_string_value (builder, raid_status);
            }
            const gchar *zfs_status = puls_smart_data_get_zfs_member_status (data);
            if (zfs_status != NULL) {
                const gchar *zfs_pool = puls_smart_data_get_zfs_pool_name (data);
                const gchar *zfs_vdev = puls_smart_data_get_zfs_vdev_type (data);
                if (zfs_pool != NULL) {
                    json_builder_set_member_name (builder, "zfs_pool_name");
                    json_builder_add_string_value (builder, zfs_pool);
                }
                if (zfs_vdev != NULL) {
                    json_builder_set_member_name (builder, "zfs_vdev_type");
                    json_builder_add_string_value (builder, zfs_vdev);
                }
                json_builder_set_member_name (builder, "zfs_member_status");
                json_builder_add_string_value (builder, zfs_status);
            }
            const gchar *nqn = puls_smart_data_get_nvme_subsys_nqn (data);
            if (nqn != NULL) {
                json_builder_set_member_name (builder, "nvme_subsys_nqn");
                json_builder_add_string_value (builder, nqn);
            }
            const gchar *wwid = puls_smart_data_get_nvme_wwid (data);
            if (wwid != NULL) {
                json_builder_set_member_name (builder, "nvme_wwid");
                json_builder_add_string_value (builder, wwid);
            }
            guint16 nvme_vid = puls_smart_data_get_nvme_vendor_id (data);
            if (nvme_vid > 0) {
                json_builder_set_member_name (builder, "nvme_vendor_id");
                json_builder_add_int_value (builder, (gint64)nvme_vid);
            }
            guint16 nvme_svid = puls_smart_data_get_nvme_subsystem_vendor_id (data);
            if (nvme_svid > 0) {
                json_builder_set_member_name (builder, "nvme_subsystem_vendor_id");
                json_builder_add_int_value (builder, (gint64)nvme_svid);
            }
            guint16 nvme_cid = puls_smart_data_get_nvme_controller_id (data);
            if (nvme_cid > 0) {
                json_builder_set_member_name (builder, "nvme_controller_id");
                json_builder_add_int_value (builder, (gint64)nvme_cid);
            }
            guint32 nvme_oui = puls_smart_data_get_nvme_ieee_oui_id (data);
            if (nvme_oui > 0) {
                g_autofree gchar *oui_str = g_strdup_printf ("%02X:%02X:%02X",
                                                             (nvme_oui >> 16) & 0xFF,
                                                             (nvme_oui >> 8) & 0xFF,
                                                             nvme_oui & 0xFF);
                json_builder_set_member_name (builder, "nvme_ieee_oui");
                json_builder_add_string_value (builder, oui_str);
            }
            guint32 nvme_nns = puls_smart_data_get_nvme_num_namespaces (data);
            if (nvme_nns > 0) {
                json_builder_set_member_name (builder, "nvme_num_namespaces");
                json_builder_add_int_value (builder, (gint64)nvme_nns);
            }
            GArray *nvme_ps = puls_smart_data_get_nvme_power_states (data);
            if (nvme_ps != NULL && nvme_ps->len > 0) {
                json_builder_set_member_name (builder, "nvme_power_states");
                json_builder_begin_array (builder);
                for (guint i = 0; i < nvme_ps->len; i++) {
                    PulsNvmePowerState *ps = &g_array_index (nvme_ps, PulsNvmePowerState, i);
                    json_builder_begin_object (builder);
                    json_builder_set_member_name (builder, "id");
                    json_builder_add_int_value (builder, (gint64)ps->id);
                    if (ps->max_power_watts >= 0.0) {
                        json_builder_set_member_name (builder, "max_power_watts");
                        json_builder_add_double_value (builder, ps->max_power_watts);
                    }
                    json_builder_set_member_name (builder, "non_operational");
                    json_builder_add_boolean_value (builder, ps->non_operational);
                    json_builder_set_member_name (builder, "entry_latency_us");
                    json_builder_add_int_value (builder, (gint64)ps->entry_latency_us);
                    json_builder_set_member_name (builder, "exit_latency_us");
                    json_builder_add_int_value (builder, (gint64)ps->exit_latency_us);
                    json_builder_end_object (builder);
                }
                json_builder_end_array (builder);
            }
            json_builder_set_member_name (builder, "model");
            json_builder_add_string_value (builder, puls_smart_data_get_model_name (data) ? puls_smart_data_get_model_name (data) : "Unknown");
            json_builder_set_member_name (builder, "serial");
            json_builder_add_string_value (builder, puls_smart_data_get_serial_number (data) ? puls_smart_data_get_serial_number (data) : "Unknown");
            json_builder_set_member_name (builder, "firmware");
            json_builder_add_string_value (builder, puls_smart_data_get_firmware_version (data) ? puls_smart_data_get_firmware_version (data) : "Unknown");
            const gchar *vendor = puls_smart_data_get_vendor (data);
            if (vendor != NULL) {
                json_builder_set_member_name (builder, "vendor");
                json_builder_add_string_value (builder, vendor);
            }
            const gchar *scsi_rev = puls_smart_data_get_scsi_revision (data);
            if (scsi_rev != NULL) {
                json_builder_set_member_name (builder, "scsi_revision");
                json_builder_add_string_value (builder, scsi_rev);
            }
            gint64 grown_defects = puls_smart_data_get_scsi_grown_defect_list (data);
            if (grown_defects >= 0) {
                json_builder_set_member_name (builder, "scsi_grown_defect_list");
                json_builder_add_int_value (builder, grown_defects);
            }
            gint scsi_endurance = puls_smart_data_get_scsi_endurance_used_pct (data);
            if (scsi_endurance >= 0) {
                json_builder_set_member_name (builder, "scsi_endurance_used_pct");
                json_builder_add_int_value (builder, (gint64)scsi_endurance);
            }
            const gchar *scsi_health = puls_smart_data_get_scsi_health_str (data);
            if (scsi_health != NULL) {
                json_builder_set_member_name (builder, "scsi_health");
                json_builder_add_string_value (builder, scsi_health);
            }
            json_builder_set_member_name (builder, "drive_type");
            json_builder_add_string_value (builder, puls_drive_type_to_string (puls_smart_data_get_drive_type (data)));
            json_builder_set_member_name (builder, "transport_protocol");
            json_builder_add_string_value (builder, puls_transport_protocol_to_string (puls_smart_data_get_transport_protocol (data)));
            json_builder_set_member_name (builder, "interface");
            json_builder_add_string_value (builder, puls_smart_data_get_interface_type (data) ? puls_smart_data_get_interface_type (data) : "Unknown");
            json_builder_set_member_name (builder, "transfer_mode");
            json_builder_add_string_value (builder, puls_smart_data_get_transfer_mode (data) ? puls_smart_data_get_transfer_mode (data) : "Unknown");
            json_builder_set_member_name (builder, "form_factor");
            json_builder_add_string_value (builder, puls_smart_data_get_form_factor (data) ? puls_smart_data_get_form_factor (data) : "Unknown");
            json_builder_set_member_name (builder, "capacity_bytes");
            json_builder_add_int_value (builder, (gint64)puls_smart_data_get_capacity_bytes (data));
            json_builder_set_member_name (builder, "logical_sector_size");
            json_builder_add_int_value (builder, (gint64)puls_smart_data_get_logical_sector_size (data));
            json_builder_set_member_name (builder, "physical_sector_size");
            json_builder_add_int_value (builder, (gint64)puls_smart_data_get_physical_sector_size (data));
            json_builder_set_member_name (builder, "supports_trim");
            json_builder_add_boolean_value (builder, puls_smart_data_get_supports_trim (data));
            json_builder_set_member_name (builder, "supports_write_cache");
            json_builder_add_boolean_value (builder, puls_smart_data_get_supports_write_cache (data));
            gint wc_state = puls_smart_data_get_write_cache_state (data);
            if (wc_state >= 0) {
                json_builder_set_member_name (builder, "write_cache_state");
                json_builder_add_string_value (builder, wc_state ? "Enabled" : "Disabled");
            }
            gint ncq_qd = puls_smart_data_get_ncq_queue_depth (data);
            if (ncq_qd > 0) {
                json_builder_set_member_name (builder, "ncq_queue_depth");
                json_builder_add_int_value (builder, (gint64)ncq_qd);
            }
            const gchar *sec_str = puls_smart_data_get_ata_security_state_str (data);
            if (sec_str != NULL) {
                json_builder_set_member_name (builder, "ata_security_state");
                json_builder_add_string_value (builder, sec_str);
                json_builder_set_member_name (builder, "ata_security_locked");
                json_builder_add_boolean_value (builder, puls_smart_data_get_ata_security_locked (data));
                json_builder_set_member_name (builder, "ata_security_frozen");
                json_builder_add_boolean_value (builder, puls_smart_data_get_ata_security_frozen (data));
            }
            json_builder_set_member_name (builder, "rotation_rpm");
            json_builder_add_int_value (builder, puls_smart_data_get_rotation_rpm (data));
            json_builder_set_member_name (builder, "temperature_c");
            json_builder_add_int_value (builder, puls_smart_data_get_temperature (data));

            PulsHealthStatus hs = puls_smart_data_get_health (data);
            const gchar *hs_str = (hs == PULS_HEALTH_GOOD) ? "Good" :
                                  (hs == PULS_HEALTH_CAUTION) ? "Caution" :
                                  (hs == PULS_HEALTH_BAD) ? "Bad" : "Unknown";
            json_builder_set_member_name (builder, "health_status");
            json_builder_add_string_value (builder, hs_str);
            json_builder_set_member_name (builder, "health_percent");
            json_builder_add_int_value (builder, puls_smart_data_get_health_percent (data));
            json_builder_set_member_name (builder, "power_on_hours");
            json_builder_add_int_value (builder, (gint64)puls_smart_data_get_power_on_hours (data));
            json_builder_set_member_name (builder, "power_cycles");
            json_builder_add_int_value (builder, (gint64)puls_smart_data_get_power_cycle_count (data));
            PulsPowerState pstate = puls_smart_data_get_power_state (data);
            if (pstate != PULS_POWER_STATE_UNKNOWN) {
                json_builder_set_member_name (builder, "power_state");
                json_builder_add_string_value (builder, puls_power_state_to_string (pstate));
            }
            gint smartctl_exit = puls_smart_data_get_smartctl_exit_status (data);
            if (smartctl_exit >= 0) {
                json_builder_set_member_name (builder, "smartctl_exit_status");
                json_builder_add_int_value (builder, (gint64)smartctl_exit);
            }
            gint sc_exit = puls_smart_data_get_smartctl_exit_status (data);
            if (sc_exit >= 0) {
                json_builder_set_member_name (builder, "smartctl_exit_status");
                json_builder_add_int_value (builder, sc_exit);
            }

            GList *parts = puls_get_disk_partitions (path);
            if (parts) {
                json_builder_set_member_name (builder, "partitions");
                json_builder_begin_array (builder);
                for (GList *pl = parts; pl != NULL; pl = pl->next) {
                    PulsPartitionInfo *p = pl->data;
                    json_builder_begin_object (builder);
                    json_builder_set_member_name (builder, "device_path");
                    json_builder_add_string_value (builder, p->device_path ? p->device_path : "");
                    json_builder_set_member_name (builder, "mount_point");
                    json_builder_add_string_value (builder, p->mount_point ? p->mount_point : "");
                    json_builder_set_member_name (builder, "fs_type");
                    json_builder_add_string_value (builder, p->fs_type ? p->fs_type : "");
                    json_builder_set_member_name (builder, "total_bytes");
                    json_builder_add_int_value (builder, (gint64)p->total_bytes);
                    json_builder_set_member_name (builder, "available_bytes");
                    json_builder_add_int_value (builder, (gint64)p->available_bytes);
                    json_builder_end_object (builder);
                }
                json_builder_end_array (builder);
                g_list_free_full (parts, (GDestroyNotify)puls_partition_info_free);
            }

            json_builder_end_object (builder);
        }

        json_builder_end_array (builder);
        json_builder_end_object (builder);

        g_autoptr(JsonGenerator) gen = json_generator_new ();
        g_autoptr(JsonNode) root = json_builder_get_root (builder);
        json_generator_set_root (gen, root);
        json_generator_set_pretty (gen, TRUE);
        g_autofree gchar *json_text = json_generator_to_data (gen, NULL);
        g_print ("%s\n", json_text);
        return 0;
    }

    g_print ("PULS DiskInfo %s — Storage Health Report\n", PULS_VERSION);
    g_print ("Found %u storage device(s):\n\n", count);

    for (GList *l = devices; l != NULL; l = l->next) {
        const gchar *path = l->data;
        PulsSmartData *data = puls_disk_manager_get_smart_data (manager, path);
        if (!data)
            continue;

        PulsHealthStatus hs = puls_smart_data_get_health (data);
        const gchar *hs_str = (hs == PULS_HEALTH_GOOD) ? "Good" :
                              (hs == PULS_HEALTH_CAUTION) ? "Caution" :
                              (hs == PULS_HEALTH_BAD) ? "Bad" : "Unknown";
        gint temp = puls_smart_data_get_temperature (data);
        g_autofree gchar *temp_str = puls_format_temperature (temp);
        g_autofree gchar *cap_str = puls_format_bytes_exact (puls_smart_data_get_capacity_bytes (data));
        g_autofree gchar *hours_str = puls_format_hours (puls_smart_data_get_power_on_hours (data));

        g_print ("- Device:        %s\n", path);
        const gchar *ctrl_path = puls_smart_data_get_controller_path (data);
        if (ctrl_path != NULL) {
            guint32 nsid = puls_smart_data_get_nvme_nsid (data);
            if (nsid > 0)
                g_print ("  Controller:    %s (Namespace ID: %u)\n", ctrl_path, nsid);
            else
                g_print ("  Controller:    %s\n", ctrl_path);
        }
        const gchar *sg_path = puls_smart_data_get_scsi_generic_path (data);
        if (sg_path != NULL)
            g_print ("  SCSI Generic:  %s\n", sg_path);
        const gchar *raid_status = puls_smart_data_get_raid_member_status (data);
        if (raid_status != NULL)
            g_print ("  RAID Status:   %s\n", raid_status);
        const gchar *zfs_status = puls_smart_data_get_zfs_member_status (data);
        if (zfs_status != NULL)
            g_print ("  ZFS Status:    %s\n", zfs_status);
        const gchar *wwid = puls_smart_data_get_nvme_wwid (data);
        if (wwid != NULL)
            g_print ("  NVMe WWID:     %s\n", wwid);
        guint16 nvme_vid = puls_smart_data_get_nvme_vendor_id (data);
        guint32 nvme_oui = puls_smart_data_get_nvme_ieee_oui_id (data);
        guint32 nvme_nns = puls_smart_data_get_nvme_num_namespaces (data);
        if (nvme_vid > 0 || nvme_oui > 0 || nvme_nns > 0) {
            g_print ("  NVMe Specs:    VID=0x%04X, OUI=%02X:%02X:%02X, Namespaces=%u\n",
                     nvme_vid,
                     (nvme_oui >> 16) & 0xFF,
                     (nvme_oui >> 8) & 0xFF,
                     nvme_oui & 0xFF,
                     nvme_nns);
        }
        GArray *nvme_ps = puls_smart_data_get_nvme_power_states (data);
        if (nvme_ps != NULL && nvme_ps->len > 0)
            g_print ("  Power States:  %u profiles\n", nvme_ps->len);
        g_print ("  Model:         %s\n", puls_smart_data_get_model_name (data) ? puls_smart_data_get_model_name (data) : "Unknown");
        g_print ("  Serial:        %s\n", puls_smart_data_get_serial_number (data) ? puls_smart_data_get_serial_number (data) : "Unknown");
        g_print ("  Firmware:      %s\n", puls_smart_data_get_firmware_version (data) ? puls_smart_data_get_firmware_version (data) : "Unknown");
        const gchar *vendor = puls_smart_data_get_vendor (data);
        if (vendor != NULL)
            g_print ("  Vendor:        %s\n", vendor);
        const gchar *scsi_health = puls_smart_data_get_scsi_health_str (data);
        if (scsi_health != NULL)
            g_print ("  SCSI Health:   %s\n", scsi_health);
        gint64 grown_defects = puls_smart_data_get_scsi_grown_defect_list (data);
        if (grown_defects >= 0)
            g_print ("  Grown Defects: %" G_GINT64_FORMAT "\n", grown_defects);

        PulsDriveType dtype = puls_smart_data_get_drive_type (data);
        if (dtype != PULS_DRIVE_TYPE_UNKNOWN)
            g_print ("  Drive Type:    %s\n", puls_drive_type_to_string (dtype));

        const gchar *iface = puls_smart_data_get_interface_type (data);
        const gchar *tmode = puls_smart_data_get_transfer_mode (data);
        if (iface && iface[0] != '\0')
            g_print ("  Interface:     %s\n", iface);
        if (tmode && tmode[0] != '\0')
            g_print ("  Transfer Mode: %s\n", tmode);

        const gchar *ff = puls_smart_data_get_form_factor (data);
        if (ff && ff[0] != '\0' && g_strcmp0 (ff, "Unknown") != 0)
            g_print ("  Form Factor:   %s\n", ff);

        g_print ("  Capacity:      %s\n", cap_str);

        guint32 log_sec = puls_smart_data_get_logical_sector_size (data);
        guint32 phys_sec = puls_smart_data_get_physical_sector_size (data);
        if (log_sec > 0 || phys_sec > 0)
            g_print ("  Sector Sizes:  %u B logical, %u B physical\n", log_sec, phys_sec);

        gboolean trim = puls_smart_data_get_supports_trim (data);
        g_print ("  TRIM Support:  %s\n", trim ? "Supported" : "Not Supported");

        gboolean wc = puls_smart_data_get_supports_write_cache (data);
        g_print ("  Write Cache:   %s\n", wc ? "Enabled" : "Disabled / Unsupported");

        gint ncq_qd = puls_smart_data_get_ncq_queue_depth (data);
        if (ncq_qd > 0)
            g_print ("  NCQ Depth:     %d\n", ncq_qd);

        const gchar *sec_str = puls_smart_data_get_ata_security_state_str (data);
        if (sec_str != NULL)
            g_print ("  ATA Security:  %s\n", sec_str);

        gint rpm = puls_smart_data_get_rotation_rpm (data);
        if (rpm == 0)
            g_print ("  Rotation Rate: Solid State Device (SSD)\n");
        else if (rpm > 0)
            g_print ("  Rotation Rate: %d RPM\n", rpm);

        g_print ("  Health Status: %s (%d%%)\n", hs_str, puls_smart_data_get_health_percent (data));
        g_print ("  Temperature:   %s\n", temp_str);
        g_print ("  Power-On Time: %s\n", hours_str);
        g_print ("  Power Cycles:  %" G_GUINT64_FORMAT "\n", puls_smart_data_get_power_cycle_count (data));
        PulsPowerState pstate = puls_smart_data_get_power_state (data);
        if (pstate != PULS_POWER_STATE_UNKNOWN)
            g_print ("  Power State:   %s\n", puls_power_state_to_string (pstate));

        /* Partitions */
        GList *parts = puls_get_disk_partitions (path);
        if (parts) {
            g_print ("  Partitions:\n");
            for (GList *pl = parts; pl != NULL; pl = pl->next) {
                PulsPartitionInfo *p = pl->data;
                if (p->total_bytes > 0) {
                    g_autofree gchar *p_total = puls_format_bytes (p->total_bytes);
                    g_print ("    • %s on %s (%s, %s)\n",
                             p->device_path, p->mount_point ? p->mount_point : "—",
                             p->fs_type ? p->fs_type : "unknown", p_total);
                } else {
                    g_print ("    • %s on %s (%s)\n",
                             p->device_path, p->mount_point ? p->mount_point : "—",
                             p->fs_type ? p->fs_type : "unknown");
                }
            }
            g_list_free_full (parts, (GDestroyNotify)puls_partition_info_free);
        }
        g_print ("\n");
    }

    return 0;
}

int
main (int argc, char *argv[])
{
    setlocale (LC_ALL, "");
    puls_log_init ();

    g_autoptr(GOptionContext) context = g_option_context_new ("- S.M.A.R.T. disk health monitor and benchmark");
    g_option_context_add_main_entries (context, cli_entries, NULL);
    g_option_context_set_ignore_unknown_options (context, TRUE);

    GError *error = NULL;
    if (!g_option_context_parse (context, &argc, &argv, &error)) {
        PULS_LOG_ERROR ("Option parsing failed: %s", error ? error->message : "unknown error");
        g_printerr ("Option parsing failed: %s\n", error ? error->message : "unknown error");
        g_clear_error (&error);
        return 1;
    }

    PULS_LOG_DEBUG ("PULS DiskInfo starting up (version %s)", PULS_VERSION);

    if (opt_mock) {
        puls_set_mock_mode_enabled (TRUE);
    }

    if (opt_version) {
        g_print ("PULS DiskInfo %s\n", PULS_VERSION);
        return 0;
    }

    if (opt_headless || opt_json) {
        int rc = run_headless_scan (opt_json);
        puls_helper_shutdown ();
        return rc;
    }

    if (!gtk_init_check ()) {
        g_printerr ("Error: Cannot open display. Use --headless for terminal mode or --version.\n");
        return 1;
    }

    adw_init ();

    g_autoptr(PulsApplication) app = puls_application_new ();
    return g_application_run (G_APPLICATION (app), argc, argv);
}
