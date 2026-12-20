/*
 * puls-smart-parser.c
 *
 * Parses smartctl -a -j JSON output into PulsSmartData objects.
 * Handles both ATA/SATA and NVMe JSON schemas.
 *
 * Copyright (C) 2026 Barın Güzeldemirci
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "puls-smart-parser.h"
#include "puls-utils.h"
#include "../helper/puls-helper-protocol.h"
#include <errno.h>
#include <json-glib/json-glib.h>
#include <stdlib.h>
#include <string.h>

static JsonObject *
json_object_get_object_safe (JsonObject  *obj,
                             const gchar *member)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return NULL;

    JsonNode *node = json_object_get_member (obj, member);
    if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node))
        return NULL;

    return json_node_get_object (node);
}

static JsonArray *
json_object_get_array_safe (JsonObject  *obj,
                            const gchar *member)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return NULL;

    JsonNode *node = json_object_get_member (obj, member);
    if (node == NULL || !JSON_NODE_HOLDS_ARRAY (node))
        return NULL;

    return json_node_get_array (node);
}

static JsonObject *
json_array_get_object_safe (JsonArray *arr,
                            guint      index)
{
    if (arr == NULL || index >= json_array_get_length (arr))
        return NULL;

    JsonNode *node = json_array_get_element (arr, index);
    if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node))
        return NULL;

    return json_node_get_object (node);
}

static const gchar *
json_object_get_string_safe (JsonObject  *obj,
                             const gchar *member)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return NULL;

    JsonNode *node = json_object_get_member (obj, member);
    if (node != NULL && JSON_NODE_HOLDS_VALUE (node) &&
        json_node_get_value_type (node) == G_TYPE_STRING) {
        return json_node_get_string (node);
    }

    return NULL;
}

static gint64
json_object_get_int_safe (JsonObject  *obj,
                          const gchar *member,
                          gint64       default_val)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return default_val;

    JsonNode *node = json_object_get_member (obj, member);
    if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
        return default_val;

    GType vtype = json_node_get_value_type (node);
    if (vtype == G_TYPE_INT64 || vtype == G_TYPE_INT || vtype == G_TYPE_UINT64)
        return json_node_get_int (node);
    if (vtype == G_TYPE_DOUBLE)
        return (gint64)json_node_get_double (node);
    if (vtype == G_TYPE_STRING) {
        const gchar *s = json_node_get_string (node);
        if (s != NULL && *s != '\0') {
            gchar *endptr = NULL;
            errno = 0;
            gint64 parsed = g_ascii_strtoll (s, &endptr, 10);
            if (errno == 0 && endptr != s && *endptr == '\0')
                return parsed;
        }
    }

    return default_val;
}

static gboolean
json_object_get_boolean_safe (JsonObject  *obj,
                              const gchar *member,
                              gboolean     default_val)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return default_val;

    JsonNode *node = json_object_get_member (obj, member);
    if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
        return default_val;

    GType vtype = json_node_get_value_type (node);
    if (vtype == G_TYPE_BOOLEAN)
        return json_node_get_boolean (node);
    if (vtype == G_TYPE_INT64 || vtype == G_TYPE_INT)
        return json_node_get_int (node) != 0;

    return default_val;
}

static gboolean
json_object_has_valid_boolean (JsonObject  *obj,
                               const gchar *member,
                               gboolean    *out_val)
{
    if (obj == NULL || member == NULL || !json_object_has_member (obj, member))
        return FALSE;

    JsonNode *node = json_object_get_member (obj, member);
    if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
        return FALSE;

    GType vtype = json_node_get_value_type (node);
    if (vtype == G_TYPE_BOOLEAN) {
        if (out_val)
            *out_val = json_node_get_boolean (node);
        return TRUE;
    }
    if (vtype == G_TYPE_INT64 || vtype == G_TYPE_INT) {
        if (out_val)
            *out_val = json_node_get_int (node) != 0;
        return TRUE;
    }

    return FALSE;
}

static const gchar *
sata_speed_to_mode (const gchar *speed_str)
{
    if (speed_str == NULL)
        return NULL;
    if (strstr (speed_str, "1.5"))
        return "SATA/150";
    if (strstr (speed_str, "3.0"))
        return "SATA/300";
    if (strstr (speed_str, "6.0"))
        return "SATA/600";
    return speed_str;
}

static gboolean
parse_hex_oui_string (const gchar *str, guint32 *out_oui)
{
    if (str == NULL || *str == '\0')
        return FALSE;

    const gchar *p = str;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
        p += 2;

    gchar hex[7];
    gsize n = 0;
    for (; *p != '\0'; p++) {
        if (*p == ':' || *p == '-' || *p == ' ')
            continue;
        if (!g_ascii_isxdigit (*p) || n >= 6)
            return FALSE;
        hex[n++] = *p;
    }

    if (n == 0)
        return FALSE;
    hex[n] = '\0';

    gchar *endptr = NULL;
    errno = 0;
    guint64 val = g_ascii_strtoull (hex, &endptr, 16);
    if (errno != 0 || endptr == hex || *endptr != '\0' || val > 0xFFFFFFULL)
        return FALSE;

    if (out_oui)
        *out_oui = (guint32)val;
    return TRUE;
}

static gdouble
parse_power_watts_string (const gchar *str)
{
    if (str == NULL || *str == '\0')
        return -1.0;

    gchar *endptr = NULL;
    errno = 0;
    gdouble val = g_ascii_strtod (str, &endptr);
    if (errno != 0 || endptr == str || val < 0.0)
        return -1.0;

    while (*endptr == ' ' || *endptr == '\t')
        endptr++;

    if (g_ascii_strncasecmp (endptr, "mW", 2) == 0)
        return val / 1000.0;

    return val;
}

static void
parse_nvme_power_states (JsonObject    *root,
                         PulsSmartData *data)
{
    JsonArray *ps_arr = json_object_get_array_safe (root, "nvme_power_states");
    if (ps_arr == NULL)
        return;

    guint len = json_array_get_length (ps_arr);
    for (guint i = 0; i < len && i < 64; i++) {
        JsonObject *entry = json_array_get_object_safe (ps_arr, i);
        if (entry == NULL)
            continue;

        PulsNvmePowerState ps = { 0 };
        ps.max_power_watts = -1.0;

        gint64 id = json_object_get_int_safe (entry, "id", (gint64)i);
        if (id < 0 || id > 31)
            continue;
        ps.id = (guint8)id;

        JsonObject *mp = json_object_get_object_safe (entry, "max_power");
        if (mp == NULL)
            mp = json_object_get_object_safe (entry, "operational_power");
        if (mp != NULL) {
            const gchar *mp_str = json_object_get_string_safe (mp, "string");
            if (mp_str && *mp_str) {
                ps.label = g_strdup (mp_str);
                ps.max_power_watts = parse_power_watts_string (mp_str);
            }
            if (ps.max_power_watts < 0.0 && json_object_has_member (mp, "value")) {
                JsonNode *vnode = json_object_get_member (mp, "value");
                if (vnode != NULL && JSON_NODE_HOLDS_VALUE (vnode)) {
                    GType vtype = json_node_get_value_type (vnode);
                    gdouble raw = -1.0;
                    if (vtype == G_TYPE_DOUBLE)
                        raw = json_node_get_double (vnode);
                    else if (vtype == G_TYPE_INT64 || vtype == G_TYPE_INT || vtype == G_TYPE_UINT64)
                        raw = (gdouble)json_node_get_int (vnode);

                    if (raw >= 0.0) {
                        const gchar *units = json_object_get_string_safe (mp, "units");
                        gint64 scale = json_object_get_int_safe (mp, "scale", -1);
                        if (units != NULL && g_ascii_strcasecmp (units, "mW") == 0) {
                            ps.max_power_watts = (scale == 0) ? (raw / 10000.0) : (raw / 1000.0);
                        } else if (scale == 0) {
                            ps.max_power_watts = raw * 0.0001;
                        } else if (scale == 1) {
                            ps.max_power_watts = raw * 0.01;
                        } else {
                            ps.max_power_watts = raw;
                        }
                    }
                }
            }
        } else if (json_object_has_member (entry, "max_power")) {
            const gchar *mp_str = json_object_get_string_safe (entry, "max_power");
            if (mp_str && *mp_str) {
                ps.label = g_strdup (mp_str);
                ps.max_power_watts = parse_power_watts_string (mp_str);
            }
        }

        if (ps.label == NULL && ps.max_power_watts >= 0.0)
            ps.label = g_strdup_printf ("%.3f W", ps.max_power_watts);

        gboolean non_op = FALSE;
        if (!json_object_has_valid_boolean (entry, "is_non_operational", &non_op)) {
            if (!json_object_has_valid_boolean (entry, "non_operational", &non_op))
                (void)json_object_has_valid_boolean (entry, "non_op", &non_op);
        }
        ps.non_operational = non_op;

        gint64 enlat = json_object_get_int_safe (entry, "entry_latency_us", -1);
        if (enlat < 0)
            enlat = json_object_get_int_safe (entry, "enlat", 0);
        ps.entry_latency_us = (enlat > 0) ? (guint32)enlat : 0;

        gint64 exlat = json_object_get_int_safe (entry, "exit_latency_us", -1);
        if (exlat < 0)
            exlat = json_object_get_int_safe (entry, "exlat", 0);
        ps.exit_latency_us = (exlat > 0) ? (guint32)exlat : 0;

        puls_smart_data_add_nvme_power_state (data, &ps);
        g_free (ps.label);
    }
}

static void
parse_nvme_identification (JsonObject    *root,
                           PulsSmartData *data)
{
    JsonObject *pci_vendor = json_object_get_object_safe (root, "nvme_pci_vendor");
    if (pci_vendor != NULL) {
        gint64 vid = json_object_get_int_safe (pci_vendor, "id", -1);
        if (vid > 0 && vid <= 0xFFFF)
            puls_smart_data_set_nvme_vendor_id (data, (guint16)vid);

        gint64 svid = json_object_get_int_safe (pci_vendor, "subsystem_id", -1);
        if (svid > 0 && svid <= 0xFFFF)
            puls_smart_data_set_nvme_subsystem_vendor_id (data, (guint16)svid);
    }

    gint64 ctrl_id = json_object_get_int_safe (root, "nvme_controller_id", -1);
    if (ctrl_id > 0 && ctrl_id <= 0xFFFF)
        puls_smart_data_set_nvme_controller_id (data, (guint16)ctrl_id);

    if (json_object_has_member (root, "nvme_ieee_oui_id")) {
        gint64 oui_int = json_object_get_int_safe (root, "nvme_ieee_oui_id", -1);
        if (oui_int >= 0 && oui_int <= 0xFFFFFF) {
            puls_smart_data_set_nvme_ieee_oui_id (data, (guint32)oui_int);
        } else {
            const gchar *oui_str = json_object_get_string_safe (root, "nvme_ieee_oui_id");
            guint32 parsed_oui = 0;
            if (parse_hex_oui_string (oui_str, &parsed_oui))
                puls_smart_data_set_nvme_ieee_oui_id (data, parsed_oui);
        }
    }

    gint64 n_ns = json_object_get_int_safe (root, "nvme_number_of_namespaces", -1);
    if (n_ns > 0 && n_ns <= G_MAXUINT32) {
        puls_smart_data_set_nvme_num_namespaces (data, (guint32)n_ns);
    } else {
        JsonArray *ns_arr = json_object_get_array_safe (root, "nvme_namespaces");
        if (ns_arr != NULL && json_array_get_length (ns_arr) > 0)
            puls_smart_data_set_nvme_num_namespaces (data, json_array_get_length (ns_arr));
    }

    parse_nvme_power_states (root, data);
}

static void
parse_ata_security (JsonObject    *root,
                    PulsSmartData *data)
{
    JsonObject *sec = json_object_get_object_safe (root, "ata_security");
    if (sec == NULL)
        return;

    const gchar *raw_str = json_object_get_string_safe (sec, "string");
    gint64 state_mask = json_object_get_int_safe (sec, "state", -1);
    g_autofree gchar *lower = (raw_str && *raw_str) ? g_ascii_strdown (raw_str, -1) : NULL;

    gboolean supported = FALSE;
    gboolean enabled   = FALSE;
    gboolean locked    = FALSE;
    gboolean frozen    = FALSE;

    if (!json_object_has_valid_boolean (sec, "supported", &supported)) {
        if (state_mask >= 0)
            supported = (state_mask & 0x0001) != 0;
        else if (lower != NULL)
            supported = (strstr (lower, "supported") != NULL &&
                         strstr (lower, "not supported") == NULL);
    }

    if (!json_object_has_valid_boolean (sec, "enabled", &enabled)) {
        if (state_mask >= 0)
            enabled = (state_mask & 0x0002) != 0;
        else if (lower != NULL)
            enabled = (strstr (lower, "enabled") != NULL &&
                       strstr (lower, "not enabled") == NULL);
    }

    if (!json_object_has_valid_boolean (sec, "locked", &locked)) {
        if (state_mask >= 0)
            locked = (state_mask & 0x0004) != 0;
        else if (lower != NULL)
            locked = (strstr (lower, "locked") != NULL &&
                      strstr (lower, "not locked") == NULL);
    }

    if (!json_object_has_valid_boolean (sec, "frozen", &frozen)) {
        if (state_mask >= 0)
            frozen = (state_mask & 0x0008) != 0;
        else if (lower != NULL)
            frozen = (strstr (lower, "frozen") != NULL &&
                      strstr (lower, "not frozen") == NULL);
    }

    if (enabled || locked || frozen)
        supported = TRUE;

    puls_smart_data_set_ata_security_supported (data, supported);
    puls_smart_data_set_ata_security_enabled (data, enabled);
    puls_smart_data_set_ata_security_locked (data, locked);
    puls_smart_data_set_ata_security_frozen (data, frozen);

    if (raw_str && *raw_str) {
        puls_smart_data_set_ata_security_state_str (data, raw_str);
    } else if (!supported) {
        puls_smart_data_set_ata_security_state_str (data, "Not Supported");
    } else {
        g_autoptr(GString) s = g_string_new ("Supported");
        g_string_append (s, enabled ? ", Enabled" : ", Disabled");
        if (locked)
            g_string_append (s, ", Locked");
        if (frozen)
            g_string_append (s, ", Frozen");
        puls_smart_data_set_ata_security_state_str (data, s->str);
    }
}

static void
parse_device_info (JsonObject    *root,
                   PulsSmartData *data)
{
    JsonObject *device = json_object_get_object_safe (root, "device");
    if (device != NULL) {
        const gchar *name = json_object_get_string_safe (device, "name");
        if (name && *name)
            puls_smart_data_set_device_path (data, name);

        const gchar *protocol = json_object_get_string_safe (device, "protocol");
        if (protocol && *protocol)
            puls_smart_data_set_interface_type (data, protocol);
    }

    const gchar *model = json_object_get_string_safe (root, "model_name");
    if (model && *model)
        puls_smart_data_set_model_name (data, model);

    const gchar *serial = json_object_get_string_safe (root, "serial_number");
    if (serial && *serial)
        puls_smart_data_set_serial_number (data, serial);

    const gchar *fw = json_object_get_string_safe (root, "firmware_version");
    if (fw && *fw)
        puls_smart_data_set_firmware_version (data, fw);

    JsonObject *cap = json_object_get_object_safe (root, "user_capacity");
    if (cap != NULL) {
        gint64 bytes = json_object_get_int_safe (cap, "bytes", -1);
        if (bytes >= 0)
            puls_smart_data_set_capacity_bytes (data, (guint64)bytes);
    }

    gint64 lbs = json_object_get_int_safe (root, "logical_block_size", 0);
    if (lbs > 0 && lbs <= 65536)
        puls_smart_data_set_logical_sector_size (data, (guint32)lbs);

    gint64 pbs = json_object_get_int_safe (root, "physical_block_size", 0);
    if (pbs > 0 && pbs <= 65536)
        puls_smart_data_set_physical_sector_size (data, (guint32)pbs);

    JsonObject *ff_obj = json_object_get_object_safe (root, "form_factor");
    if (ff_obj != NULL) {
        const gchar *ff_name = json_object_get_string_safe (ff_obj, "name");
        if (ff_name == NULL)
            ff_name = json_object_get_string_safe (ff_obj, "string");
        if (ff_name && *ff_name)
            puls_smart_data_set_form_factor (data, ff_name);
    }

    gint64 rpm = json_object_get_int_safe (root, "rotation_rate", -1);
    if (rpm >= 0 && rpm <= 100000)
        puls_smart_data_set_rotation_rpm (data, (gint)rpm);

    JsonObject *ata_v = json_object_get_object_safe (root, "ata_version");
    if (ata_v != NULL) {
        const gchar *v_str = json_object_get_string_safe (ata_v, "string");
        if (v_str && *v_str)
            puls_smart_data_set_standard (data, v_str);
    }

    JsonObject *nvme_v = json_object_get_object_safe (root, "nvme_version");
    if (nvme_v != NULL) {
        const gchar *v_str = json_object_get_string_safe (nvme_v, "string");
        if (v_str && *v_str) {
            g_autofree gchar *fmt = g_str_has_prefix (v_str, "NVMe")
                                    ? g_strdup (v_str)
                                    : g_strdup_printf ("NVMe %s", v_str);
            puls_smart_data_set_standard (data, fmt);
            puls_smart_data_set_protocol_version (data, fmt);
        }
    }

    const gchar *sata_v_str = NULL;
    JsonObject *sata_v = json_object_get_object_safe (root, "sata_version");
    if (sata_v != NULL) {
        sata_v_str = json_object_get_string_safe (sata_v, "string");
        if (sata_v_str && *sata_v_str) {
            puls_smart_data_set_protocol_version (data, sata_v_str);
            if (!puls_smart_data_get_standard (data))
                puls_smart_data_set_standard (data, sata_v_str);
        }
    }

    gboolean have_speed_iface = FALSE;
    gboolean have_transfer_mode = FALSE;
    JsonObject *speed_obj = json_object_get_object_safe (root, "interface_speed");
    if (speed_obj != NULL) {
        const gchar *curr_mode = NULL;
        const gchar *max_mode = NULL;

        JsonObject *curr_obj = json_object_get_object_safe (speed_obj, "current");
        if (curr_obj != NULL) {
            const gchar *s = json_object_get_string_safe (curr_obj, "string");
            curr_mode = sata_speed_to_mode (s);
            if (s && *s) {
                g_autofree gchar *iface = g_strdup_printf ("SATA %s", s);
                puls_smart_data_set_interface_type (data, iface);
                have_speed_iface = TRUE;
            }
        }
        JsonObject *max_obj = json_object_get_object_safe (speed_obj, "max");
        if (max_obj != NULL) {
            const gchar *s = json_object_get_string_safe (max_obj, "string");
            max_mode = sata_speed_to_mode (s);
        }

        if (curr_mode && max_mode) {
            g_autofree gchar *mode = g_strdup_printf ("%s | %s", curr_mode, max_mode);
            puls_smart_data_set_transfer_mode (data, mode);
            have_transfer_mode = TRUE;
        } else if (curr_mode) {
            puls_smart_data_set_transfer_mode (data, curr_mode);
            have_transfer_mode = TRUE;
        }
    }

    if (sata_v_str && *sata_v_str) {
        const gchar *derived_speed = NULL;
        if (strstr (sata_v_str, "6.0 Gb/s"))
            derived_speed = "6.0 Gb/s";
        else if (strstr (sata_v_str, "3.0 Gb/s"))
            derived_speed = "3.0 Gb/s";
        else if (strstr (sata_v_str, "1.5 Gb/s"))
            derived_speed = "1.5 Gb/s";

        if (!have_speed_iface) {
            if (derived_speed != NULL) {
                g_autofree gchar *iface = g_strdup_printf ("SATA %s", derived_speed);
                puls_smart_data_set_interface_type (data, iface);
            } else {
                puls_smart_data_set_interface_type (data, sata_v_str);
            }
        }
        if (!have_transfer_mode && derived_speed != NULL)
            puls_smart_data_set_transfer_mode (data, sata_speed_to_mode (derived_speed));
    }

    gboolean explicit_smart_enabled = FALSE;
    JsonObject *smart_sup = json_object_get_object_safe (root, "smart_support");
    if (smart_sup != NULL) {
        gboolean avail = FALSE;
        if (json_object_has_valid_boolean (smart_sup, "available", &avail))
            puls_smart_data_set_smart_available (data, avail);

        gboolean en = FALSE;
        if (json_object_has_valid_boolean (smart_sup, "enabled", &en)) {
            puls_smart_data_set_smart_enabled (data, en);
            explicit_smart_enabled = TRUE;
        }
    }

    if (!explicit_smart_enabled) {
        JsonObject *smart_status_obj = json_object_get_object_safe (root, "smart_status");
        if (smart_status_obj != NULL)
            puls_smart_data_set_smart_enabled (data, TRUE);
    }

    JsonObject *trim_obj = json_object_get_object_safe (root, "trim");
    if (trim_obj != NULL) {
        gboolean trim_supported = json_object_get_boolean_safe (trim_obj, "supported", FALSE);
        puls_smart_data_set_supports_trim (data, trim_supported);
    }

    JsonObject *apm_obj = json_object_get_object_safe (root, "apm");
    if (apm_obj != NULL) {
        gboolean apm_supported = json_object_get_boolean_safe (apm_obj, "supported", FALSE);
        puls_smart_data_set_supports_apm (data, apm_supported);
    }

    JsonObject *aam_obj = json_object_get_object_safe (root, "aam");
    if (aam_obj != NULL) {
        gboolean aam_supported = json_object_get_boolean_safe (aam_obj, "supported", FALSE);
        puls_smart_data_set_supports_aam (data, aam_supported);
    }

    JsonObject *wc_obj = json_object_get_object_safe (root, "write_cache");
    if (wc_obj == NULL)
        wc_obj = json_object_get_object_safe (root, "wcache");
    if (wc_obj != NULL) {
        gboolean wc_enabled = FALSE;
        if (json_object_has_valid_boolean (wc_obj, "enabled", &wc_enabled))
            puls_smart_data_set_write_cache_state (data, wc_enabled ? 1 : 0);
    }

    JsonObject *ncq_obj = json_object_get_object_safe (root, "sata_ncq");
    if (ncq_obj != NULL) {
        gboolean has_sup = FALSE;
        gboolean ncq_supported = FALSE;
        has_sup = json_object_has_valid_boolean (ncq_obj, "supported", &ncq_supported);
        if (has_sup)
            puls_smart_data_set_supports_ncq (data, ncq_supported);

        gint64 qd = json_object_get_int_safe (ncq_obj, "queue_depth", -1);
        if (qd > 0 && qd <= 256) {
            puls_smart_data_set_ncq_queue_depth (data, (gint)qd);
            if (!has_sup)
                puls_smart_data_set_supports_ncq (data, TRUE);
        }
    }
    if (puls_smart_data_get_ncq_queue_depth (data) < 0) {
        gint64 qd = json_object_get_int_safe (root, "ncq_queue_depth", -1);
        if (qd > 0 && qd <= 256)
            puls_smart_data_set_ncq_queue_depth (data, (gint)qd);
    }

    JsonObject *ds_obj = json_object_get_object_safe (root, "sata_devsleep");
    if (ds_obj != NULL) {
        gboolean ds_supported = json_object_get_boolean_safe (ds_obj, "supported", FALSE);
        puls_smart_data_set_supports_devsleep (data, ds_supported);
    }

    parse_ata_security (root, data);
    parse_nvme_identification (root, data);
}

static void
parse_health_status (JsonObject    *root,
                     PulsSmartData *data)
{
    JsonObject *status = json_object_get_object_safe (root, "smart_status");
    if (status == NULL)
        return;

    gboolean passed = FALSE;
    if (!json_object_has_valid_boolean (status, "passed", &passed))
        return;

    puls_smart_data_set_health (data, passed ? PULS_HEALTH_GOOD : PULS_HEALTH_BAD);
}

static void
parse_temperature (JsonObject    *root,
                   PulsSmartData *data)
{
    gint64 current = -1;
    JsonObject *temp = json_object_get_object_safe (root, "temperature");
    if (temp != NULL) {
        current = json_object_get_int_safe (temp, "current", -1);
    } else if (json_object_has_member (root, "temperature")) {
        /* Some non-standard bridges or legacy exports emit scalar integer temperature */
        current = json_object_get_int_safe (root, "temperature", -1);
    }

    if (current >= -50 && current <= 200)
        puls_smart_data_set_temperature (data, (gint)current);
}

static void
parse_ata_attributes (JsonObject    *root,
                      PulsSmartData *data)
{
    JsonObject *smart_attrs = json_object_get_object_safe (root, "ata_smart_attributes");
    if (smart_attrs == NULL)
        return;

    JsonArray *table = json_object_get_array_safe (smart_attrs, "table");
    if (table == NULL)
        return;

    guint len = json_array_get_length (table);
    gboolean has_caution = FALSE;

    for (guint i = 0; i < len; i++) {
        JsonObject *entry = json_array_get_object_safe (table, i);
        if (entry == NULL)
            continue;

        gint64 id_val = json_object_get_int_safe (entry, "id", 0);
        const gchar *attr_name = json_object_get_string_safe (entry, "name");
        if (id_val <= 0 || id_val > 255) {
            if (attr_name == NULL || *attr_name == '\0')
                continue;
            id_val = 0;
        }
        if ((attr_name == NULL || *attr_name == '\0') &&
            !json_object_has_member (entry, "value") &&
            !json_object_has_member (entry, "raw")) {
            continue;
        }

        PulsSmartAttribute attr = { 0 };
        attr.id        = (guint8)id_val;
        attr.name      = g_strdup (attr_name);
        attr.current   = (gint)json_object_get_int_safe (entry, "value", 0);
        attr.worst     = (gint)json_object_get_int_safe (entry, "worst", 0);
        attr.threshold = (gint)json_object_get_int_safe (entry, "thresh", 0);

        JsonObject *raw = json_object_get_object_safe (entry, "raw");
        if (raw != NULL) {
            gint64 rval = json_object_get_int_safe (raw, "value", 0);
            attr.raw_value = (rval >= 0) ? (guint64)rval : 0;
            attr.raw_string = g_strdup (json_object_get_string_safe (raw, "string"));
        } else if (json_object_has_member (entry, "raw")) {
            /* Graceful containment when "raw" is encoded as scalar or string */
            gint64 rval = json_object_get_int_safe (entry, "raw", -1);
            if (rval >= 0)
                attr.raw_value = (guint64)rval;
            else
                attr.raw_string = g_strdup (json_object_get_string_safe (entry, "raw"));
        }

        const gchar *when = json_object_get_string_safe (entry, "when_failed");
        if (when != NULL) {
            if (g_strcmp0 (when, "past") == 0)
                attr.failed_past = TRUE;
            else if (g_strcmp0 (when, "now") == 0 ||
                     g_strcmp0 (when, "FAILING_NOW") == 0)
                attr.failing_now = TRUE;
        }

        if (attr.threshold > 0 && attr.current > 0) {
            gint margin = attr.current - attr.threshold;
            if (margin <= 10 && margin > 0)
                has_caution = TRUE;
        }

        if (attr.failing_now)
            puls_smart_data_set_health (data, PULS_HEALTH_BAD);

        puls_smart_data_add_ata_attribute (data, &attr);

        g_free (attr.name);
        g_free (attr.raw_string);
    }

    if (has_caution && puls_smart_data_get_health (data) == PULS_HEALTH_GOOD)
        puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
}

static gboolean
parse_leading_u64 (const gchar *str, guint64 *out_val)
{
    if (str == NULL)
        return FALSE;

    while (*str == ' ' || *str == '\t')
        str++;
    if (!g_ascii_isdigit (*str))
        return FALSE;

    gchar *endptr = NULL;
    errno = 0;
    guint64 val = g_ascii_strtoull (str, &endptr, 10);
    if (errno != 0 || endptr == str)
        return FALSE;

    if (out_val)
        *out_val = val;
    return TRUE;
}

/**
 * puls_smart_detect_poh_unit:
 * @attr_name: (nullable): ATA attribute name (e.g. `"Power_On_Minutes"`).
 * @raw_string: (nullable): Formatted `raw.string` from `smartctl`.
 * @model_hint: (nullable): Drive model string for vendor heuristics.
 *
 * Detects the unit encoding used by a vendor power-on counter.
 *
 * Returns: Detected #PulsPohUnit (defaults to %PULS_POH_UNIT_HOURS).
 */
PulsPohUnit
puls_smart_detect_poh_unit (const gchar *attr_name,
                            const gchar *raw_string,
                            const gchar *model_hint)
{
    if (raw_string != NULL && *raw_string != '\0') {
        g_autofree gchar *lower_raw = g_ascii_strdown (raw_string, -1);
        /* Explicit hours+minutes format such as "1234h+30m+12.345s" */
        if (strstr (lower_raw, "h+") != NULL)
            return PULS_POH_UNIT_HOURS;
        if (strstr (lower_raw, "x100h") != NULL || strstr (lower_raw, "100-hour") != NULL ||
            strstr (lower_raw, "100 hour") != NULL) {
            return PULS_POH_UNIT_HUNDRED_HOURS;
        }
        if (strstr (lower_raw, "half-hour") != NULL || strstr (lower_raw, "half_hour") != NULL ||
            strstr (lower_raw, "half hour") != NULL || strstr (lower_raw, "x30m") != NULL) {
            return PULS_POH_UNIT_HALF_HOURS;
        }
        if (strstr (lower_raw, " min") != NULL || strstr (lower_raw, "minutes") != NULL)
            return PULS_POH_UNIT_MINUTES;
        if (strstr (lower_raw, " sec") != NULL || strstr (lower_raw, "seconds") != NULL)
            return PULS_POH_UNIT_SECONDS;
    }

    if (attr_name != NULL && *attr_name != '\0') {
        g_autofree gchar *lower_name = g_ascii_strdown (attr_name, -1);
        if (strstr (lower_name, "100hour") != NULL || strstr (lower_name, "100_hour") != NULL ||
            strstr (lower_name, "100-hour") != NULL) {
            return PULS_POH_UNIT_HUNDRED_HOURS;
        }
        if (strstr (lower_name, "half_hour") != NULL || strstr (lower_name, "half-hour") != NULL ||
            strstr (lower_name, "halfhour") != NULL) {
            return PULS_POH_UNIT_HALF_HOURS;
        }
        if (strstr (lower_name, "minute") != NULL)
            return PULS_POH_UNIT_MINUTES;
        if (strstr (lower_name, "second") != NULL)
            return PULS_POH_UNIT_SECONDS;
    }

    if (model_hint != NULL && *model_hint != '\0') {
        g_autofree gchar *lower_model = g_ascii_strdown (model_hint, -1);
        if (strstr (lower_model, "maxtor") != NULL)
            return PULS_POH_UNIT_MINUTES;
    }

    return PULS_POH_UNIT_HOURS;
}

/**
 * puls_smart_normalize_power_on_hours:
 * @raw_value: Raw numeric counter value.
 * @attr_name: (nullable): ATA attribute name hint.
 * @raw_string: (nullable): Formatted `smartctl` `raw.string`.
 * @model_hint: (nullable): Drive model hint for vendor quirks.
 * @explicit_unit: Explicit #PulsPohUnit, or %PULS_POH_UNIT_HOURS to auto-detect.
 *
 * Normalizes vendor-specific power-on counters (hours, half-hours, minutes,
 * seconds, 100-hour units, packed `"<H>h+<M>m"` strings, and `Hours_and_Msec`
 * 32-bit packing) into standard operating hours.
 *
 * Returns: Normalized power-on hours.
 */
guint64
puls_smart_normalize_power_on_hours (guint64      raw_value,
                                     const gchar *attr_name,
                                     const gchar *raw_string,
                                     const gchar *model_hint,
                                     PulsPohUnit  explicit_unit)
{
    /* Formatted "<H>h+<M>m..." directly yields exact hours regardless of raw packing */
    if (raw_string != NULL && *raw_string != '\0') {
        const gchar *p = raw_string;
        while (*p == ' ' || *p == '\t')
            p++;
        if (g_ascii_isdigit (*p)) {
            gchar *endptr = NULL;
            errno = 0;
            guint64 parsed = g_ascii_strtoull (p, &endptr, 10);
            if (errno == 0 && endptr != p && (*endptr == 'h' || *endptr == 'H') &&
                (endptr[1] == '+' || endptr[1] == '\0' || endptr[1] == ' ')) {
                return parsed;
            }
        }
    }

    /* Power_On_Hours_and_Msec packs milliseconds in upper 32 bits, hours in low 32 bits */
    if (attr_name != NULL) {
        g_autofree gchar *lower_name = g_ascii_strdown (attr_name, -1);
        if (strstr (lower_name, "msec") != NULL)
            return raw_value & 0xFFFFFFFFULL;
    }

    PulsPohUnit unit = explicit_unit;
    if (unit == PULS_POH_UNIT_HOURS)
        unit = puls_smart_detect_poh_unit (attr_name, raw_string, model_hint);

    guint64 value = raw_value;
    if (raw_string != NULL && unit != PULS_POH_UNIT_HOURS) {
        guint64 str_num = 0;
        if (parse_leading_u64 (raw_string, &str_num) &&
            (raw_value == 0 || raw_value > 0xFFFFFFFFULL)) {
            value = str_num;
        }
    }

    switch (unit) {
    case PULS_POH_UNIT_HALF_HOURS:
        return value / 2ULL;
    case PULS_POH_UNIT_MINUTES:
        return value / 60ULL;
    case PULS_POH_UNIT_SECONDS:
        return value / 3600ULL;
    case PULS_POH_UNIT_HUNDRED_HOURS:
        return (value <= G_MAXUINT64 / 100ULL) ? (value * 100ULL) : G_MAXUINT64;
    case PULS_POH_UNIT_HOURS:
    default:
        /* Guard Maxtor-style packed high bits on plain Power_On_Hours (> 100 years) */
        if (value > 876000ULL) {
            guint64 low32 = value & 0xFFFFFFFFULL;
            if (low32 > 0 && low32 <= 876000ULL)
                return low32;
        }
        return value;
    }
}

/**
 * puls_smart_normalize_power_cycles:
 * @raw_value: Raw numeric power cycle counter.
 * @raw_string: (nullable): Formatted `smartctl` `raw.string`.
 *
 * Normalizes vendor power-cycle counters, preferring the leading decimal value
 * from @raw_string when @raw_value contains packed high-order vendor bytes.
 *
 * Returns: Normalized power cycle count.
 */
guint64
puls_smart_normalize_power_cycles (guint64      raw_value,
                                   const gchar *raw_string)
{
    guint64 parsed = 0;
    if (parse_leading_u64 (raw_string, &parsed) &&
        (raw_value == 0 || raw_value > 0xFFFFFFFFULL)) {
        return parsed;
    }

    if (raw_value > 0xFFFFFFFFULL)
        return raw_value & 0xFFFFFFFFULL;

    return raw_value;
}

static void
parse_power_on_stats (JsonObject    *root,
                      PulsSmartData *data)
{
    JsonObject *pot = json_object_get_object_safe (root, "power_on_time");
    if (pot != NULL) {
        gint64 hours = json_object_get_int_safe (pot, "hours", -1);
        if (hours >= 0) {
            puls_smart_data_set_power_on_hours (data, (guint64)hours);
        } else {
            gint64 mins = json_object_get_int_safe (pot, "minutes", -1);
            gint64 half_h = json_object_get_int_safe (pot, "half_hours", -1);
            gint64 secs = json_object_get_int_safe (pot, "seconds", -1);
            if (mins >= 0)
                puls_smart_data_set_power_on_hours (data, (guint64)mins / 60ULL);
            else if (half_h >= 0)
                puls_smart_data_set_power_on_hours (data, (guint64)half_h / 2ULL);
            else if (secs >= 0)
                puls_smart_data_set_power_on_hours (data, (guint64)secs / 3600ULL);
        }
    }

    gint64 pcc = json_object_get_int_safe (root, "power_cycle_count", -1);
    if (pcc >= 0)
        puls_smart_data_set_power_cycle_count (data, (guint64)pcc);
}

static guint64
mul_u64_sat (guint64 a, guint64 b)
{
    if (a == 0 || b == 0)
        return 0;
    if (a > G_MAXUINT64 / b)
        return G_MAXUINT64;
    return a * b;
}

/**
 * puls_smart_detect_data_unit:
 * @attr_name: (nullable): ATA attribute name (e.g. `"Host_Writes_32MiB"`).
 * @raw_string: (nullable): Formatted `raw.string` from `smartctl`.
 *
 * Detects the unit scaling for ATA lifetime read/write attributes (ID 241/242).
 *
 * Returns: Detected #PulsDataUnit (defaults to %PULS_DATA_UNIT_LBA_512).
 */
PulsDataUnit
puls_smart_detect_data_unit (const gchar *attr_name,
                             const gchar *raw_string)
{
    if (attr_name != NULL && *attr_name != '\0') {
        g_autofree gchar *lower = g_ascii_strdown (attr_name, -1);
        if (strstr (lower, "32mib") != NULL || strstr (lower, "32mb") != NULL)
            return PULS_DATA_UNIT_32MIB;
        if (strstr (lower, "gib") != NULL)
            return PULS_DATA_UNIT_GIB;
        if (strstr (lower, "mib") != NULL)
            return PULS_DATA_UNIT_MIB;
        if (strstr (lower, "_gb") != NULL || strstr (lower, " gb") != NULL)
            return PULS_DATA_UNIT_GB;
    }

    if (raw_string != NULL && *raw_string != '\0') {
        g_autofree gchar *lower = g_ascii_strdown (raw_string, -1);
        if (strstr (lower, "32mib") != NULL)
            return PULS_DATA_UNIT_32MIB;
        if (strstr (lower, "gib") != NULL)
            return PULS_DATA_UNIT_GIB;
        if (strstr (lower, "mib") != NULL)
            return PULS_DATA_UNIT_MIB;
    }

    return PULS_DATA_UNIT_LBA_512;
}

/**
 * puls_smart_nvme_data_units_to_bytes:
 * @data_units: NVMe SMART log `data_units_read` or `data_units_written` count.
 *
 * Converts NVMe 1,000 * 512-byte Data Units into bytes with overflow saturation.
 * For example, `1,000,000` Data Units = `512,000,000,000` bytes (512 GB SI).
 *
 * Returns: Total bytes (saturated at %G_MAXUINT64).
 */
guint64
puls_smart_nvme_data_units_to_bytes (guint64 data_units)
{
    return mul_u64_sat (data_units, PULS_NVME_DATA_UNIT_BYTES);
}

/**
 * puls_smart_ata_lbas_to_bytes:
 * @raw_value: Raw ATA attribute value (ID 241 / ID 242).
 * @sector_size: Sector size in bytes when using LBA units (`0` defaults to `512`).
 * @attr_name: (nullable): Attribute name hint for vendor-specific units.
 * @raw_string: (nullable): Attribute `raw.string` hint.
 * @explicit_unit: Explicit #PulsDataUnit, or %PULS_DATA_UNIT_LBA_512 to auto-detect.
 *
 * Converts ATA lifetime read/write counters into bytes with overflow saturation.
 *
 * Returns: Total bytes (saturated at %G_MAXUINT64).
 */
guint64
puls_smart_ata_lbas_to_bytes (guint64      raw_value,
                              guint32      sector_size,
                              const gchar *attr_name,
                              const gchar *raw_string,
                              PulsDataUnit explicit_unit)
{
    PulsDataUnit unit = explicit_unit;
    if (unit == PULS_DATA_UNIT_LBA_512)
        unit = puls_smart_detect_data_unit (attr_name, raw_string);

    switch (unit) {
    case PULS_DATA_UNIT_NVME_DU:
        return puls_smart_nvme_data_units_to_bytes (raw_value);
    case PULS_DATA_UNIT_32MIB:
        return mul_u64_sat (raw_value, 32ULL * 1024ULL * 1024ULL);
    case PULS_DATA_UNIT_GIB:
        return mul_u64_sat (raw_value, 1024ULL * 1024ULL * 1024ULL);
    case PULS_DATA_UNIT_MIB:
        return mul_u64_sat (raw_value, 1024ULL * 1024ULL);
    case PULS_DATA_UNIT_GB:
        return mul_u64_sat (raw_value, 1000ULL * 1000ULL * 1000ULL);
    case PULS_DATA_UNIT_LBA_512:
    default: {
        guint64 sec = (sector_size > 0) ? (guint64)sector_size : 512ULL;
        return mul_u64_sat (raw_value, sec);
    }
    }
}

static guint64
clamp_nonneg_u64 (JsonObject *obj, const gchar *member)
{
    gint64 val = json_object_get_int_safe (obj, member, 0);
    return (val >= 0) ? (guint64)val : 0;
}

static void
parse_nvme_health (JsonObject    *root,
                   PulsSmartData *data)
{
    JsonObject *log = json_object_get_object_safe (root, "nvme_smart_health_information_log");
    if (log == NULL)
        return;

    PulsNvmeHealth health = { 0 };

    gint64 cw = json_object_get_int_safe (log, "critical_warning", 0);
    gint64 spare = json_object_get_int_safe (log, "available_spare", 0);
    gint64 spare_thresh = json_object_get_int_safe (log, "available_spare_threshold", 0);
    gint64 pct_used = json_object_get_int_safe (log, "percentage_used", 0);
    gint64 temp = json_object_get_int_safe (log, "temperature", -1);

    health.critical_warning          = (guint8)CLAMP (cw, 0, 255);
    health.temperature               = (temp >= -50 && temp <= 200) ? (gint)temp : -1;
    health.available_spare           = (guint8)CLAMP (spare, 0, 100);
    health.available_spare_threshold = (guint8)CLAMP (spare_thresh, 0, 100);
    health.percentage_used           = (guint8)CLAMP (pct_used, 0, 255);
    health.data_units_read           = clamp_nonneg_u64 (log, "data_units_read");
    health.data_units_written        = clamp_nonneg_u64 (log, "data_units_written");
    health.host_read_commands        = clamp_nonneg_u64 (log, "host_reads");
    health.host_write_commands       = clamp_nonneg_u64 (log, "host_writes");
    health.controller_busy_time      = clamp_nonneg_u64 (log, "controller_busy_time");
    health.power_cycles              = clamp_nonneg_u64 (log, "power_cycles");
    health.power_on_hours            = clamp_nonneg_u64 (log, "power_on_hours");
    health.unsafe_shutdowns          = clamp_nonneg_u64 (log, "unsafe_shutdowns");
    health.media_errors              = clamp_nonneg_u64 (log, "media_errors");
    health.error_log_entries         = clamp_nonneg_u64 (log, "num_err_log_entries");

    puls_smart_data_set_nvme_health (data, &health);

    if (puls_smart_data_get_temperature (data) < 0 && health.temperature >= 0)
        puls_smart_data_set_temperature (data, health.temperature);

    if (puls_smart_data_get_power_on_hours (data) == 0 && health.power_on_hours > 0)
        puls_smart_data_set_power_on_hours (data, health.power_on_hours);

    if (puls_smart_data_get_power_cycle_count (data) == 0 && health.power_cycles > 0)
        puls_smart_data_set_power_cycle_count (data, health.power_cycles);

    if (health.data_units_written > 0)
        puls_smart_data_set_total_bytes_written (data,
            puls_smart_nvme_data_units_to_bytes (health.data_units_written));

    if (health.data_units_read > 0)
        puls_smart_data_set_total_bytes_read (data,
            puls_smart_nvme_data_units_to_bytes (health.data_units_read));

    if (health.critical_warning != 0) {
        puls_smart_data_set_health (data, PULS_HEALTH_BAD);
    } else if ((health.available_spare_threshold > 0 &&
                health.available_spare <= health.available_spare_threshold) ||
               health.percentage_used >= 90) {
        if (puls_smart_data_get_health (data) != PULS_HEALTH_BAD)
            puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
    }
}

static void
parse_self_test_status (JsonObject    *root,
                        PulsSmartData *data)
{
    JsonObject *ct = json_object_get_object_safe (root, "current_testing");
    if (ct == NULL) {
        puls_smart_data_set_self_test_in_progress (data, FALSE);
        puls_smart_data_set_self_test_percent (data, 0);
        puls_smart_data_set_self_test_status_str (data, NULL);
        puls_smart_data_set_self_test_type_str (data, NULL);
        return;
    }

    puls_smart_data_set_self_test_in_progress (data, TRUE);

    gint64 remaining = json_object_get_int_safe (ct, "remaining_percent", 100);
    gint percent = 100 - (gint)CLAMP (remaining, 0, 100);
    puls_smart_data_set_self_test_percent (data, percent);

    JsonObject *status_obj = json_object_get_object_safe (ct, "status");
    if (status_obj != NULL) {
        const gchar *status_str = json_object_get_string_safe (status_obj, "string");
        if (status_str)
            puls_smart_data_set_self_test_status_str (data, status_str);
    }

    JsonObject *type_obj = json_object_get_object_safe (ct, "type");
    if (type_obj != NULL) {
        const gchar *type_str = json_object_get_string_safe (type_obj, "string");
        if (type_str)
            puls_smart_data_set_self_test_type_str (data, type_str);
    }
}

static gint
extract_exit_status_from_root (JsonObject *root)
{
    if (root == NULL || !json_object_has_member (root, "smartctl"))
        return -1;

    JsonNode *sc_node = json_object_get_member (root, "smartctl");
    if (sc_node == NULL || !JSON_NODE_HOLDS_OBJECT (sc_node))
        return -1;

    JsonObject *sc = json_node_get_object (sc_node);
    gint64 val = json_object_get_int_safe (sc, "exit_status", -1);
    return (val < 0) ? -1 : (gint)(val & 0xFF);
}

static gchar *
dup_trimmed_nonempty (const gchar *str)
{
    if (str == NULL || *str == '\0')
        return NULL;

    gchar *copy = g_strdup (str);
    g_strstrip (copy);
    if (copy[0] == '\0') {
        g_free (copy);
        return NULL;
    }
    return copy;
}

static gboolean
json_looks_like_scsi_device (JsonObject *root)
{
    JsonObject *device = json_object_get_object_safe (root, "device");
    if (device != NULL) {
        const gchar *proto = json_object_get_string_safe (device, "protocol");
        const gchar *type  = json_object_get_string_safe (device, "type");
        if (proto != NULL &&
            (g_ascii_strcasecmp (proto, "SCSI") == 0 ||
             g_ascii_strcasecmp (proto, "SAS") == 0)) {
            return TRUE;
        }
        if (type != NULL &&
            (g_ascii_strcasecmp (type, "scsi") == 0 ||
             g_ascii_strcasecmp (type, "sas") == 0)) {
            return TRUE;
        }
    }

    if (json_object_has_member (root, "scsi_version") ||
        json_object_has_member (root, "scsi_transport_protocol") ||
        json_object_has_member (root, "scsi_grown_defect_list") ||
        json_object_has_member (root, "scsi_start_stop_cycle_counter") ||
        json_object_has_member (root, "scsi_error_counter_log") ||
        json_object_has_member (root, "scsi_percentage_used_endurance_indicator")) {
        return TRUE;
    }

    if (json_object_has_member (root, "vendor") &&
        (json_object_has_member (root, "product") ||
         json_object_has_member (root, "revision"))) {
        return TRUE;
    }

    return FALSE;
}

static void
parse_scsi_data (JsonObject    *root,
                 PulsSmartData *data)
{
    if (!json_looks_like_scsi_device (root))
        return;

    const gchar *raw_vendor = json_object_get_string_safe (root, "vendor");
    if (raw_vendor == NULL)
        raw_vendor = json_object_get_string_safe (root, "scsi_vendor");
    g_autofree gchar *vendor = dup_trimmed_nonempty (raw_vendor);
    if (vendor != NULL)
        puls_smart_data_set_vendor (data, vendor);

    const gchar *raw_product = json_object_get_string_safe (root, "product");
    if (raw_product == NULL)
        raw_product = json_object_get_string_safe (root, "scsi_product");
    g_autofree gchar *product = dup_trimmed_nonempty (raw_product);
    if (product != NULL)
        puls_smart_data_set_scsi_product (data, product);

    const gchar *raw_rev = json_object_get_string_safe (root, "revision");
    if (raw_rev == NULL)
        raw_rev = json_object_get_string_safe (root, "scsi_revision");
    g_autofree gchar *revision = dup_trimmed_nonempty (raw_rev);
    if (revision != NULL) {
        puls_smart_data_set_scsi_revision (data, revision);
        if (puls_smart_data_get_firmware_version (data) == NULL)
            puls_smart_data_set_firmware_version (data, revision);
    }

    if (puls_smart_data_get_model_name (data) == NULL) {
        if (vendor != NULL && product != NULL) {
            g_autofree gchar *combined = g_strdup_printf ("%s %s", vendor, product);
            puls_smart_data_set_model_name (data, combined);
        } else if (product != NULL) {
            puls_smart_data_set_model_name (data, product);
        } else if (vendor != NULL) {
            puls_smart_data_set_model_name (data, vendor);
        }
    }

    if (puls_smart_data_get_serial_number (data) == NULL) {
        g_autofree gchar *serial = dup_trimmed_nonempty (
            json_object_get_string_safe (root, "scsi_serial_number"));
        if (serial != NULL)
            puls_smart_data_set_serial_number (data, serial);
    }

    const gchar *scsi_ver = json_object_get_string_safe (root, "scsi_version");
    if (scsi_ver && *scsi_ver && puls_smart_data_get_standard (data) == NULL)
        puls_smart_data_set_standard (data, scsi_ver);

    /* Transport & SAS classification */
    gboolean is_sas = FALSE;
    g_autofree gchar *transport_name = NULL;

    JsonObject *tp_obj = json_object_get_object_safe (root, "scsi_transport_protocol");
    if (tp_obj != NULL) {
        const gchar *name = json_object_get_string_safe (tp_obj, "name");
        if (name && *name)
            transport_name = g_strdup (name);
    } else if (json_object_has_member (root, "scsi_transport_protocol")) {
        const gchar *name = json_object_get_string_safe (root, "scsi_transport_protocol");
        if (name && *name)
            transport_name = g_strdup (name);
    }

    if (transport_name != NULL) {
        g_autofree gchar *lower = g_ascii_strdown (transport_name, -1);
        if (strstr (lower, "sas") != NULL)
            is_sas = TRUE;
        puls_smart_data_set_interface_type (data, transport_name);
        if (puls_smart_data_get_protocol_version (data) == NULL)
            puls_smart_data_set_protocol_version (data, transport_name);
    }

    JsonObject *device = json_object_get_object_safe (root, "device");
    if (!is_sas && device != NULL) {
        const gchar *proto = json_object_get_string_safe (device, "protocol");
        const gchar *type  = json_object_get_string_safe (device, "type");
        if ((proto && g_ascii_strcasecmp (proto, "SAS") == 0) ||
            (type && g_ascii_strcasecmp (type, "sas") == 0)) {
            is_sas = TRUE;
        }
    }

    if (is_sas) {
        puls_smart_data_set_transport_protocol (data, PULS_TRANSPORT_SAS);
        gint rpm = puls_smart_data_get_rotation_rpm (data);
        if (rpm == 0)
            puls_smart_data_set_drive_type (data, PULS_DRIVE_TYPE_SAS_SSD);
        else if (rpm > 0)
            puls_smart_data_set_drive_type (data, PULS_DRIVE_TYPE_SAS_HDD);
    } else if (puls_smart_data_get_transport_protocol (data) == PULS_TRANSPORT_UNKNOWN) {
        puls_smart_data_set_transport_protocol (data, PULS_TRANSPORT_SAS);
    }

    /* Start/stop cycles */
    JsonObject *cycles_obj = json_object_get_object_safe (root, "scsi_start_stop_cycle_counter");
    if (cycles_obj != NULL) {
        gint64 cycles = json_object_get_int_safe (cycles_obj, "accumulated_start_stop_cycles", -1);
        if (cycles >= 0) {
            puls_smart_data_set_scsi_start_stop_cycles (data, (guint64)cycles);
            if (puls_smart_data_get_power_cycle_count (data) == 0 && cycles > 0)
                puls_smart_data_set_power_cycle_count (data, (guint64)cycles);
        }
    }

    /* Grown defect list */
    gint64 grown_defects = json_object_get_int_safe (root, "scsi_grown_defect_list", -1);
    if (grown_defects >= 0)
        puls_smart_data_set_scsi_grown_defect_list (data, grown_defects);

    /* Endurance indicator (SAS SSD) */
    gint64 endurance_used = json_object_get_int_safe (root, "scsi_percentage_used_endurance_indicator", -1);
    if (endurance_used >= 0 && endurance_used <= 100) {
        puls_smart_data_set_scsi_endurance_used_pct (data, (gint)endurance_used);
        if (puls_smart_data_get_health_percent (data) < 0)
            puls_smart_data_set_health_percent (data, (gint)(100 - endurance_used));
    }

    /* Uncorrected error counter log & lifetime processed GB */
    guint64 uncorrected_errors = 0;
    JsonObject *err_log = json_object_get_object_safe (root, "scsi_error_counter_log");
    if (err_log != NULL) {
        static const gchar * const phases[] = { "read", "write", "verify" };
        for (gsize i = 0; i < G_N_ELEMENTS (phases); i++) {
            JsonObject *sub = json_object_get_object_safe (err_log, phases[i]);
            if (sub != NULL) {
                gint64 uerr = json_object_get_int_safe (sub, "total_uncorrected_errors", 0);
                if (uerr > 0)
                    uncorrected_errors += (guint64)uerr;

                if (i == 0 || i == 1) {
                    const gchar *gb_str = json_object_get_string_safe (sub, "gigabytes_processed");
                    if (gb_str && *gb_str) {
                        gchar *endptr = NULL;
                        errno = 0;
                        gdouble gb = g_ascii_strtod (gb_str, &endptr);
                        if (errno == 0 && endptr != gb_str && gb > 0.0) {
                            guint64 bytes = (guint64)(gb * 1000000000.0);
                            if (i == 0 && puls_smart_data_get_total_bytes_read (data) == 0)
                                puls_smart_data_set_total_bytes_read (data, bytes);
                            else if (i == 1 && puls_smart_data_get_total_bytes_written (data) == 0)
                                puls_smart_data_set_total_bytes_written (data, bytes);
                        }
                    }
                }
            }
        }
        if (uncorrected_errors > 0 && puls_smart_data_get_error_count_total (data) == 0)
            puls_smart_data_set_error_count_total (data, uncorrected_errors);
    }

    /* SCSI/SAS health summary */
    PulsHealthStatus health = puls_smart_data_get_health (data);
    if (health == PULS_HEALTH_BAD) {
        puls_smart_data_set_scsi_health_str (data, "Failed");
    } else if (uncorrected_errors > 0) {
        puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
        g_autofree gchar *msg = g_strdup_printf ("Caution: %" G_GUINT64_FORMAT " uncorrected errors",
                                                 uncorrected_errors);
        puls_smart_data_set_scsi_health_str (data, msg);
    } else if (grown_defects > 0) {
        puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
        g_autofree gchar *msg = g_strdup_printf ("Caution: %" G_GINT64_FORMAT " grown defects",
                                                 grown_defects);
        puls_smart_data_set_scsi_health_str (data, msg);
    } else if (endurance_used >= 90) {
        puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
        g_autofree gchar *msg = g_strdup_printf ("Caution: endurance %" G_GINT64_FORMAT "%% used",
                                                 endurance_used);
        puls_smart_data_set_scsi_health_str (data, msg);
    } else if (health == PULS_HEALTH_GOOD) {
        puls_smart_data_set_scsi_health_str (data, "OK");
    }
}

static void
parse_smartctl_exit_status (JsonObject    *root,
                            PulsSmartData *data)
{
    gint exit_status = extract_exit_status_from_root (root);
    if (exit_status < 0)
        return;

    puls_smart_data_set_smartctl_exit_status (data, exit_status);

    PulsSmartctlExitInfo info;
    puls_smartctl_decode_exit_status (exit_status, &info);

    if (info.has_disk_failing) {
        puls_smart_data_set_health (data, PULS_HEALTH_BAD);
        puls_smart_data_set_smart_enabled (data, TRUE);
    } else if (info.has_prefail_warn) {
        PulsHealthStatus cur = puls_smart_data_get_health (data);
        if (cur == PULS_HEALTH_GOOD || cur == PULS_HEALTH_UNKNOWN)
            puls_smart_data_set_health (data, PULS_HEALTH_CAUTION);
    }

    if (exit_status > 0) {
        g_autofree gchar *desc = puls_smartctl_format_exit_status (exit_status);
        PULS_LOG_DEBUG ("smartctl exited with bitmask status: %s", desc);
    }
}

static guint
count_schema_anomalies (JsonObject *root)
{
    if (root == NULL)
        return 1;

    guint warnings = 0;

    static const gchar * const obj_members[] = {
        "smartctl",
        "device",
        "user_capacity",
        "form_factor",
        "ata_version",
        "nvme_version",
        "sata_version",
        "interface_speed",
        "smart_support",
        "smart_status",
        "write_cache",
        "sata_ncq",
        "ata_security",
        "ata_smart_attributes",
        "power_on_time",
        "nvme_pci_vendor",
        "nvme_smart_health_information_log",
        "current_testing",
        "ata_smart_error_log",
        "scsi_start_stop_cycle_counter",
        "scsi_error_counter_log",
    };

    for (gsize i = 0; i < G_N_ELEMENTS (obj_members); i++) {
        if (json_object_has_member (root, obj_members[i]) &&
            json_object_get_object_safe (root, obj_members[i]) == NULL) {
            warnings++;
        }
    }

    if (json_object_has_member (root, "json_format_version")) {
        JsonArray *varr = json_object_get_array_safe (root, "json_format_version");
        if (varr == NULL || json_array_get_length (varr) < 2)
            warnings++;
    }

    JsonObject *smart_attrs = json_object_get_object_safe (root, "ata_smart_attributes");
    if (smart_attrs != NULL && json_object_has_member (smart_attrs, "table")) {
        JsonArray *table = json_object_get_array_safe (smart_attrs, "table");
        if (table == NULL) {
            warnings++;
        } else {
            guint len = json_array_get_length (table);
            for (guint i = 0; i < len; i++) {
                if (json_array_get_object_safe (table, i) == NULL)
                    warnings++;
            }
        }
    }

    JsonObject *smart_status = json_object_get_object_safe (root, "smart_status");
    if (smart_status != NULL && !json_object_has_valid_boolean (smart_status, "passed", NULL))
        warnings++;

    if (json_object_has_member (root, "temperature") &&
        json_object_get_object_safe (root, "temperature") == NULL) {
        warnings++;
    }

    if (json_object_has_member (root, "nvme_power_states")) {
        JsonArray *ps_arr = json_object_get_array_safe (root, "nvme_power_states");
        if (ps_arr == NULL) {
            warnings++;
        } else {
            guint len = json_array_get_length (ps_arr);
            for (guint i = 0; i < len; i++) {
                if (json_array_get_object_safe (ps_arr, i) == NULL)
                    warnings++;
            }
        }
    }

    return warnings;
}

static gboolean
verify_recovered_object_json (const gchar *candidate)
{
    if (candidate == NULL || *candidate == '\0')
        return FALSE;

    g_autoptr(JsonParser) parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, candidate, -1, NULL))
        return FALSE;

    JsonNode *root_node = json_parser_get_root (parser);
    if (root_node == NULL || !JSON_NODE_HOLDS_OBJECT (root_node))
        return FALSE;

    JsonObject *obj = json_node_get_object (root_node);
    return (obj != NULL && json_object_get_size (obj) > 0);
}

static gchar *
build_closed_json_candidate (const gchar *start,
                             gsize        prefix_len,
                             const gchar *stack,
                             gsize        depth)
{
    while (prefix_len > 0) {
        gchar c = start[prefix_len - 1];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',')
            prefix_len--;
        else
            break;
    }

    if (prefix_len == 0)
        return NULL;

    g_autoptr(GString) out = g_string_new_len (start, prefix_len);
    for (gsize i = depth; i > 0; i--)
        g_string_append_c (out, (stack[i - 1] == '{') ? '}' : ']');

    gchar *candidate = g_string_free (g_steal_pointer (&out), FALSE);
    if (verify_recovered_object_json (candidate))
        return candidate;

    g_free (candidate);
    return NULL;
}

/**
 * puls_smart_parser_recover_json_string:
 * @raw_input: (nullable): Raw stdout/stderr buffer that may be wrapped with
 *   non-JSON warning lines or truncated mid-object.
 *
 * Attempts to recover a valid non-empty JSON object from wrapped or truncated
 * `smartctl -j` output. Unrecoverable syntax errors (such as unquoted keys or
 * empty/array roots) still return %NULL.
 *
 * Returns: (transfer full) (nullable): Validated JSON object string, or %NULL.
 */
gchar *
puls_smart_parser_recover_json_string (const gchar *raw_input)
{
    if (raw_input == NULL || *raw_input == '\0')
        return NULL;

    const gchar *first_brace = strchr (raw_input, '{');
    if (first_brace == NULL)
        return NULL;

    /* Walk with string/escape/nesting awareness to handle wrapped or truncated JSON */
    gsize len = strlen (first_brace);
    gchar stack[128];
    gsize depth = 0;
    gboolean in_string = FALSE;
    gboolean escape = FALSE;

    gsize last_comma_pos = 0;
    gchar last_comma_stack[128];
    gsize last_comma_depth = 0;

    gsize last_value_end = 0;
    gchar last_value_stack[128];
    gsize last_value_depth = 0;

    for (gsize i = 0; i < len; i++) {
        gchar ch = first_brace[i];

        if (in_string) {
            if (escape) {
                escape = FALSE;
            } else if (ch == '\\') {
                escape = TRUE;
            } else if (ch == '"') {
                in_string = FALSE;
                /* Look ahead past whitespace for ':' to distinguish object key vs string value */
                gsize k = i + 1;
                while (k < len && (first_brace[k] == ' ' || first_brace[k] == '\t' ||
                                   first_brace[k] == '\r' || first_brace[k] == '\n')) {
                    k++;
                }
                if (k < len && first_brace[k] != ':' && depth > 0 && depth <= sizeof (stack)) {
                    last_value_end = i + 1;
                    last_value_depth = depth;
                    memcpy (last_value_stack, stack, depth);
                } else if (k == len && depth > 0 && stack[depth - 1] == '[') {
                    last_value_end = i + 1;
                    last_value_depth = depth;
                    memcpy (last_value_stack, stack, depth);
                }
            }
            continue;
        }

        if (ch == '"') {
            in_string = TRUE;
            continue;
        }

        if (ch == '{' || ch == '[') {
            if (depth >= sizeof (stack))
                return NULL;
            stack[depth++] = ch;
            continue;
        }

        if (ch == '}' || ch == ']') {
            if (depth == 0)
                break;
            gchar expected = (ch == '}') ? '{' : '[';
            if (stack[depth - 1] != expected)
                return NULL;
            depth--;
            if (depth == 0) {
                /* Complete top-level object extracted (strips leading/trailing noise) */
                g_autofree gchar *exact = g_strndup (first_brace, i + 1);
                if (verify_recovered_object_json (exact))
                    return g_steal_pointer (&exact);
                break;
            }
            last_value_end = i + 1;
            last_value_depth = depth;
            memcpy (last_value_stack, stack, depth);
            continue;
        }

        if (ch == ',' && depth > 0) {
            last_comma_pos = i;
            last_comma_depth = depth;
            memcpy (last_comma_stack, stack, depth);
        }
    }

    /* Try closing directly after the last complete value outside strings (if unambiguous) */
    if (!in_string && depth > 0) {
        gchar *direct = build_closed_json_candidate (first_brace, len, stack, depth);
        if (direct != NULL)
            return direct;
    }

    if (last_value_end > 0) {
        gchar *from_val = build_closed_json_candidate (first_brace, last_value_end,
                                                       last_value_stack, last_value_depth);
        if (from_val != NULL)
            return from_val;
    }

    if (last_comma_pos > 0) {
        gchar *from_comma = build_closed_json_candidate (first_brace, last_comma_pos,
                                                         last_comma_stack, last_comma_depth);
        if (from_comma != NULL)
            return from_comma;
    }

    return NULL;
}

/**
 * puls_smart_parser_validate_schema:
 * @json_str: Input JSON string.
 * @out_warning_count: (out) (optional): Number of malformed/unexpected sub-objects.
 * @error: (out) (optional): Syntax or root-type error if JSON is not an object.
 *
 * Validates that @json_str parses into a JSON object root and counts any
 * schema anomalies in known `smartctl` sections.
 *
 * Returns: %TRUE if @json_str is a valid JSON object root.
 */
gboolean
puls_smart_parser_validate_schema (const gchar  *json_str,
                                   guint        *out_warning_count,
                                   GError      **error)
{
    g_return_val_if_fail (json_str != NULL, FALSE);

    if (out_warning_count)
        *out_warning_count = 0;

    g_autoptr(JsonParser) parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, json_str, -1, error))
        return FALSE;

    JsonNode *root_node = json_parser_get_root (parser);
    if (root_node == NULL || !JSON_NODE_HOLDS_OBJECT (root_node)) {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "smartctl JSON root is not an object");
        return FALSE;
    }

    if (out_warning_count)
        *out_warning_count = count_schema_anomalies (json_node_get_object (root_node));

    return TRUE;
}

static PulsSmartData *
parse_smart_root_object (JsonObject  *root,
                         const gchar *raw_json)
{
    /* Verify smartctl JSON schema version (1.x supported) safely */
    JsonArray *varr = json_object_get_array_safe (root, "json_format_version");
    if (varr != NULL && json_array_get_length (varr) >= 2) {
        JsonNode *e0 = json_array_get_element (varr, 0);
        JsonNode *e1 = json_array_get_element (varr, 1);
        if (e0 != NULL && e1 != NULL &&
            JSON_NODE_HOLDS_VALUE (e0) && JSON_NODE_HOLDS_VALUE (e1) &&
            (json_node_get_value_type (e0) == G_TYPE_INT64 ||
             json_node_get_value_type (e0) == G_TYPE_INT) &&
            (json_node_get_value_type (e1) == G_TYPE_INT64 ||
             json_node_get_value_type (e1) == G_TYPE_INT)) {
            gint64 vmaj = json_node_get_int (e0);
            gint64 vmin = json_node_get_int (e1);
            if (vmaj != 1) {
                PULS_LOG_WARN ("Unexpected smartctl JSON schema version %" G_GINT64_FORMAT ".%" G_GINT64_FORMAT " (expected 1.x); attempting best-effort parse",
                               vmaj, vmin);
            }
        }
    }

    PulsSmartData *data = puls_smart_data_new ();

    parse_device_info (root, data);
    parse_health_status (root, data);
    parse_temperature (root, data);
    parse_ata_attributes (root, data);
    parse_power_on_stats (root, data);
    parse_nvme_health (root, data);
    parse_self_test_status (root, data);
    parse_scsi_data (root, data);
    parse_smartctl_exit_status (root, data);

    /* Fallback normalization from ATA attributes ID 9 (POH) and ID 12 (Power Cycles) */
    {
        GArray *attrs = puls_smart_data_get_ata_attributes (data);
        const gchar *model = puls_smart_data_get_model_name (data);
        if (attrs != NULL) {
            if (puls_smart_data_get_power_on_hours (data) == 0) {
                for (guint i = 0; i < attrs->len; i++) {
                    PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
                    if (attr->id == 9) {
                        guint64 norm_h = puls_smart_normalize_power_on_hours (
                            attr->raw_value, attr->name, attr->raw_string, model, PULS_POH_UNIT_HOURS);
                        puls_smart_data_set_power_on_hours (data, norm_h);
                        break;
                    }
                }
            }
            if (puls_smart_data_get_power_cycle_count (data) == 0) {
                for (guint i = 0; i < attrs->len; i++) {
                    PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
                    if (attr->id == 12) {
                        guint64 norm_c = puls_smart_normalize_power_cycles (
                            attr->raw_value, attr->raw_string);
                        puls_smart_data_set_power_cycle_count (data, norm_c);
                        break;
                    }
                }
            }
        }
    }

    PulsPowerState pstate = puls_parse_smartctl_standby_json (raw_json);
    if (pstate != PULS_POWER_STATE_UNKNOWN)
        puls_smart_data_set_power_state (data, pstate);

    const gchar *device_path = puls_smart_data_get_device_path (data);
    if (device_path && puls_smart_data_get_drive_type (data) == PULS_DRIVE_TYPE_UNKNOWN)
        puls_smart_data_set_drive_type (data, puls_detect_drive_type (device_path));

    {
        GArray *attrs = puls_smart_data_get_ata_attributes (data);
        if (attrs != NULL) {
            gboolean need_tbw = (puls_smart_data_get_total_bytes_written (data) == 0);
            gboolean need_tbr = (puls_smart_data_get_total_bytes_read (data) == 0);
            for (guint i = 0; i < attrs->len; i++) {
                PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
                if (attr->id == 241 && need_tbw) {
                    guint64 tbw = puls_smart_ata_lbas_to_bytes (
                        attr->raw_value, 512, attr->name, attr->raw_string, PULS_DATA_UNIT_LBA_512);
                    puls_smart_data_set_total_bytes_written (data, tbw);
                    need_tbw = FALSE;
                }
                if (attr->id == 242 && need_tbr) {
                    guint64 tbr = puls_smart_ata_lbas_to_bytes (
                        attr->raw_value, 512, attr->name, attr->raw_string, PULS_DATA_UNIT_LBA_512);
                    puls_smart_data_set_total_bytes_read (data, tbr);
                    need_tbr = FALSE;
                }
            }
        }
    }

    {
        GArray *attrs = puls_smart_data_get_ata_attributes (data);
        if (attrs && attrs->len > 0) {
            gint min_headroom = 100;
            gboolean any_threshold = FALSE;
            for (guint i = 0; i < attrs->len; i++) {
                PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
                if (attr->threshold > 0 && attr->current > 0) {
                    gint range = 100 - attr->threshold;
                    if (range <= 0) range = 1;
                    gint headroom = (attr->current - attr->threshold) * 100 / range;
                    headroom = CLAMP (headroom, 0, 100);
                    if (headroom < min_headroom)
                        min_headroom = headroom;
                    any_threshold = TRUE;
                }
            }
            if (any_threshold)
                puls_smart_data_set_health_percent (data, min_headroom);
        }

        PulsNvmeHealth *nvme = puls_smart_data_get_nvme_health (data);
        if (nvme) {
            gint pct = 100 - (gint)nvme->percentage_used;
            pct = CLAMP (pct, 0, 100);
            puls_smart_data_set_health_percent (data, pct);
        }
    }

    gint health_pct = puls_smart_data_get_health_percent (data);
    guint64 hours_used = puls_smart_data_get_power_on_hours (data);
    if (health_pct > 0 && health_pct < 100) {
        gint percentage_used = 100 - health_pct;
        gint days_left = -1;

        if (hours_used > 2000 && percentage_used > 0) {
            guint64 total_hours_est = hours_used * 100 / percentage_used;
            guint64 hours_left = (total_hours_est > hours_used) ? (total_hours_est - hours_used) : 0;
            days_left = (gint)(hours_left / 24);
            gint min_expected_days = health_pct * 30;
            if (days_left < min_expected_days)
                days_left = min_expected_days;
        } else {
            days_left = (gint)(health_pct * 36.5);
        }
        puls_smart_data_set_estimated_lifetime_days (data, days_left);
    } else if (health_pct == 100) {
        puls_smart_data_set_estimated_lifetime_days (data, 3650);
    }

    {
        JsonObject *cache_obj = json_object_get_object_safe (root, "ata_cache");
        if (cache_obj == NULL)
            cache_obj = json_object_get_object_safe (root, "cache");
        if (cache_obj != NULL) {
            gint64 cache_kb = json_object_get_int_safe (cache_obj, "size", 0);
            if (cache_kb > 0)
                puls_smart_data_set_buffer_size_kb (data, (guint32)cache_kb);
        }

        JsonObject *apm_obj = json_object_get_object_safe (root, "apm");
        if (apm_obj != NULL) {
            gint64 apm_val = json_object_get_int_safe (apm_obj, "level", -1);
            if (apm_val >= 0)
                puls_smart_data_set_apm_level (data, (gint)apm_val);
        }

        JsonObject *aam_obj = json_object_get_object_safe (root, "aam");
        if (aam_obj != NULL) {
            gint64 aam_val = json_object_get_int_safe (aam_obj, "level", -1);
            if (aam_val >= 0)
                puls_smart_data_set_aam_level (data, (gint)aam_val);
        }

        GArray *attrs = puls_smart_data_get_ata_attributes (data);
        if (attrs) {
            for (guint i = 0; i < attrs->len; i++) {
                PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
                if (attr->id == 3 && attr->raw_value > 0) {
                    puls_smart_data_set_spin_up_time_ms (data, (gint)(attr->raw_value & 0xFFFF));
                    break;
                }
            }
        }

        JsonObject *elog = json_object_get_object_safe (root, "ata_smart_error_log");
        JsonObject *summary = json_object_get_object_safe (elog, "summary");
        if (summary != NULL) {
            gint64 count = json_object_get_int_safe (summary, "count", 0);
            if (count > 0)
                puls_smart_data_set_error_count_total (data, (guint64)count);
        }
    }

    return data;
}

/**
 * puls_smart_parser_parse_json_with_recovery:
 * @json_str: Input `smartctl -j` JSON string.
 * @out_recovered: (out) (optional): Set to %TRUE if truncation/noise recovery
 *   was needed to repair the JSON document.
 * @out_schema_warnings: (out) (optional): Count of non-fatal malformed sub-objects
 *   safely contained while parsing remaining sections.
 * @error: (out) (optional): Error location if the input is completely unparseable.
 *
 * Parses @json_str with full error containment across malformed sub-objects and
 * best-effort recovery for wrapped or truncated JSON streams.
 *
 * Returns: (transfer full) (nullable): Parsed #PulsSmartData, or %NULL on fatal parse failure.
 */
PulsSmartData *
puls_smart_parser_parse_json_with_recovery (const gchar  *json_str,
                                            gboolean     *out_recovered,
                                            guint        *out_schema_warnings,
                                            GError      **error)
{
    g_return_val_if_fail (json_str != NULL, NULL);

    if (out_recovered)
        *out_recovered = FALSE;
    if (out_schema_warnings)
        *out_schema_warnings = 0;

    g_autoptr(JsonParser) parser = json_parser_new ();
    GError *local_err = NULL;
    const gchar *active_json = json_str;
    g_autofree gchar *recovered_buf = NULL;
    gboolean recovered = FALSE;

    if (!json_parser_load_from_data (parser, json_str, -1, &local_err)) {
        recovered_buf = puls_smart_parser_recover_json_string (json_str);
        if (recovered_buf != NULL &&
            json_parser_load_from_data (parser, recovered_buf, -1, NULL)) {
            g_clear_error (&local_err);
            active_json = recovered_buf;
            recovered = TRUE;
            PULS_LOG_INFO ("Recovered partial/wrapped smartctl JSON (%zu -> %zu bytes)",
                           strlen (json_str), strlen (recovered_buf));
        } else {
            g_propagate_error (error, local_err);
            return NULL;
        }
    }

    JsonNode *root_node = json_parser_get_root (parser);
    if (root_node == NULL || !JSON_NODE_HOLDS_OBJECT (root_node)) {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                     "smartctl JSON root is not an object");
        return NULL;
    }

    JsonObject *root = json_node_get_object (root_node);
    guint anomalies = count_schema_anomalies (root);
    if (anomalies > 0) {
        PULS_LOG_DEBUG ("Contained %u smartctl JSON schema anomalies; parsing remaining valid sections",
                        anomalies);
    }

    if (out_recovered)
        *out_recovered = recovered;
    if (out_schema_warnings)
        *out_schema_warnings = anomalies;

    return parse_smart_root_object (root, active_json);
}

PulsSmartData *
puls_smart_parser_parse_json (const gchar *json_str,
                              GError     **error)
{
    return puls_smart_parser_parse_json_with_recovery (json_str, NULL, NULL, error);
}

static gboolean
smart_device_type_supported_by_caps (PulsSmartDeviceType     dev_type,
                                     const PulsSmartctlCaps *caps)
{
    if (caps == NULL || !caps->available)
        return TRUE;

    switch (dev_type) {
    case PULS_SMART_DEVTYPE_AUTO:
        return TRUE;
    case PULS_SMART_DEVTYPE_SAT:
        return caps->supports_sat;
    case PULS_SMART_DEVTYPE_SNT_ASMEDIA:
        return caps->supports_sntasmedia;
    case PULS_SMART_DEVTYPE_SNT_JMICRON:
        return caps->supports_sntjmicron;
    case PULS_SMART_DEVTYPE_SNT_REALTEK:
        return caps->supports_sntrealtek;
    default:
        return FALSE;
    }
}

static gboolean
usb_hint_contains (const gchar *lower_hint, const gchar *needle)
{
    return (lower_hint != NULL && needle != NULL && strstr (lower_hint, needle) != NULL);
}

/**
 * puls_smart_device_type_to_flag:
 * @dev_type: Device type enum value.
 *
 * Maps @dev_type to the whitelisted `smartctl -d` argument string, or %NULL for
 * %PULS_SMART_DEVTYPE_AUTO.
 *
 * Returns: (nullable): Static device-type flag string or %NULL.
 */
const gchar *
puls_smart_device_type_to_flag (PulsSmartDeviceType dev_type)
{
    switch (dev_type) {
    case PULS_SMART_DEVTYPE_SAT:
        return PULS_HELPER_DEVTYPE_SAT;
    case PULS_SMART_DEVTYPE_SNT_ASMEDIA:
        return PULS_HELPER_DEVTYPE_SNT_ASMEDIA;
    case PULS_SMART_DEVTYPE_SNT_JMICRON:
        return PULS_HELPER_DEVTYPE_SNT_JMICRON;
    case PULS_SMART_DEVTYPE_SNT_REALTEK:
        return PULS_HELPER_DEVTYPE_SNT_REALTEK;
    case PULS_SMART_DEVTYPE_AUTO:
    default:
        return NULL;
    }
}

/**
 * puls_smart_device_type_from_usb_ids:
 * @vid: (nullable): 4-digit hex USB vendor ID.
 * @pid: (nullable): 4-digit hex USB product ID.
 * @bridge_hint: (nullable): Human-readable chipset or USB product hint string.
 *
 * Infers the most likely `smartctl -d` passthrough type for a USB bridge.
 *
 * Returns: Predicted #PulsSmartDeviceType, or %PULS_SMART_DEVTYPE_AUTO when no
 *   specific bridge preference is known.
 */
PulsSmartDeviceType
puls_smart_device_type_from_usb_ids (const gchar *vid,
                                     const gchar *pid,
                                     const gchar *bridge_hint)
{
    g_autofree gchar *lower_vid = vid ? g_ascii_strdown (vid, -1) : NULL;
    g_autofree gchar *lower_pid = pid ? g_ascii_strdown (pid, -1) : NULL;
    g_autofree gchar *lower_hint = bridge_hint ? g_ascii_strdown (bridge_hint, -1) : NULL;

    gboolean hint_nvme = usb_hint_contains (lower_hint, "nvme");
    gboolean hint_sata = usb_hint_contains (lower_hint, "sata") ||
                         usb_hint_contains (lower_hint, "hdd") ||
                         usb_hint_contains (lower_hint, "ata");

    /* ASMedia bridges (174c): SATA vs NVMe families */
    if (g_strcmp0 (lower_vid, "174c") == 0 || usb_hint_contains (lower_hint, "asmedia")) {
        if (g_strcmp0 (lower_pid, "55aa") == 0 ||
            g_strcmp0 (lower_pid, "1153") == 0 ||
            g_strcmp0 (lower_pid, "1051") == 0 ||
            g_strcmp0 (lower_pid, "1053") == 0) {
            return PULS_SMART_DEVTYPE_SAT;
        }
        if (g_strcmp0 (lower_pid, "2362") == 0 ||
            g_strcmp0 (lower_pid, "2364") == 0 ||
            g_strcmp0 (lower_pid, "2464") == 0 ||
            hint_nvme) {
            return PULS_SMART_DEVTYPE_SNT_ASMEDIA;
        }
        if (hint_sata && !hint_nvme)
            return PULS_SMART_DEVTYPE_SAT;
        return PULS_SMART_DEVTYPE_SNT_ASMEDIA;
    }

    /* Realtek bridges (0bda): RTL9210 / RTL9201 NVMe or USB-SATA */
    if (g_strcmp0 (lower_vid, "0bda") == 0 || usb_hint_contains (lower_hint, "realtek")) {
        if (g_strcmp0 (lower_pid, "9210") == 0 ||
            g_strcmp0 (lower_pid, "9201") == 0 ||
            hint_nvme) {
            return PULS_SMART_DEVTYPE_SNT_REALTEK;
        }
        if (hint_sata && !hint_nvme)
            return PULS_SMART_DEVTYPE_SAT;
        return PULS_SMART_DEVTYPE_SNT_REALTEK;
    }

    /* JMicron bridges (152d): JMS567/578/580 SATA vs JMS583 NVMe */
    if (g_strcmp0 (lower_vid, "152d") == 0 || usb_hint_contains (lower_hint, "jmicron")) {
        if (g_strcmp0 (lower_pid, "0567") == 0 ||
            g_strcmp0 (lower_pid, "0578") == 0 ||
            g_strcmp0 (lower_pid, "0580") == 0) {
            return PULS_SMART_DEVTYPE_SAT;
        }
        if (g_strcmp0 (lower_pid, "0583") == 0 || hint_nvme)
            return PULS_SMART_DEVTYPE_SNT_JMICRON;
        if (hint_sata && !hint_nvme)
            return PULS_SMART_DEVTYPE_SAT;
        return PULS_SMART_DEVTYPE_SNT_JMICRON;
    }

    /* Genesys Logic (05e3) / VIA Labs (2109) / generic SATA USB bridges */
    if (g_strcmp0 (lower_vid, "05e3") == 0 ||
        g_strcmp0 (lower_vid, "2109") == 0 ||
        (hint_sata && !hint_nvme)) {
        return PULS_SMART_DEVTYPE_SAT;
    }

    return PULS_SMART_DEVTYPE_AUTO;
}

static void
append_probe_candidate (PulsSmartDeviceType     candidate,
                        const PulsSmartctlCaps *caps,
                        PulsSmartDeviceType    *out_order,
                        guint                   max_len,
                        guint                  *io_count)
{
    if (*io_count >= max_len)
        return;

    if (!smart_device_type_supported_by_caps (candidate, caps))
        return;

    for (guint i = 0; i < *io_count; i++) {
        if (out_order[i] == candidate)
            return;
    }

    out_order[*io_count] = candidate;
    (*io_count)++;
}

/**
 * puls_smart_build_usb_probe_order:
 * @bridge_info: (nullable): USB bridge identity parsed from sysfs.
 * @caps: (nullable): Installed `smartctl` feature flags for gating `-d` types.
 * @out_order: (out caller-allocates): Output array receiving ordered candidates.
 * @max_len: Capacity of @out_order (typically %PULS_SMART_USB_PROBE_MAX_STEPS).
 *
 * Builds the deduplicated probe sequence starting with default auto-detection
 * (`-a`), followed by any prioritized chipset flag inferred from @bridge_info,
 * then the standard USB bridge fallbacks (`sat`, `sntasmedia`, `sntjmicron`,
 * `sntrealtek`), filtered to flags supported by @caps.
 *
 * Returns: Number of probe steps written into @out_order.
 */
guint
puls_smart_build_usb_probe_order (const PulsUsbBridgeInfo *bridge_info,
                                  const PulsSmartctlCaps  *caps,
                                  PulsSmartDeviceType     *out_order,
                                  guint                    max_len)
{
    g_return_val_if_fail (out_order != NULL, 0);
    g_return_val_if_fail (max_len > 0, 0);

    static const PulsSmartDeviceType fallback_seq[] = {
        PULS_SMART_DEVTYPE_SAT,
        PULS_SMART_DEVTYPE_SNT_ASMEDIA,
        PULS_SMART_DEVTYPE_SNT_JMICRON,
        PULS_SMART_DEVTYPE_SNT_REALTEK,
    };

    guint count = 0;
    append_probe_candidate (PULS_SMART_DEVTYPE_AUTO, caps, out_order, max_len, &count);

    if (bridge_info != NULL) {
        const gchar *hint = bridge_info->bridge_chip ? bridge_info->bridge_chip : bridge_info->product;
        PulsSmartDeviceType preferred = puls_smart_device_type_from_usb_ids (
            bridge_info->vendor_id, bridge_info->product_id, hint);
        if (preferred != PULS_SMART_DEVTYPE_AUTO)
            append_probe_candidate (preferred, caps, out_order, max_len, &count);
    }

    for (guint i = 0; i < G_N_ELEMENTS (fallback_seq); i++)
        append_probe_candidate (fallback_seq[i], caps, out_order, max_len, &count);

    return count;
}

/**
 * puls_smart_json_has_device_data:
 * @json_str: (nullable): Raw `smartctl -j` JSON output.
 *
 * Checks whether @json_str is valid JSON containing either a valid standby/sleep
 * power report or SMART device telemetry (`smart_status`, ATA attributes, NVMe
 * health log, or SCSI cycle counters), rather than an unknown-bridge error stub.
 *
 * Returns: %TRUE if @json_str holds usable drive telemetry.
 */
gboolean
puls_smart_json_has_device_data (const gchar *json_str)
{
    if (json_str == NULL || *json_str == '\0')
        return FALSE;

    if (puls_power_state_is_sleeping (puls_parse_smartctl_standby_json (json_str)))
        return TRUE;

    g_autoptr(JsonParser) parser = json_parser_new ();
    g_autofree gchar *recovered = NULL;
    if (!json_parser_load_from_data (parser, json_str, -1, NULL)) {
        recovered = puls_smart_parser_recover_json_string (json_str);
        if (recovered == NULL || !json_parser_load_from_data (parser, recovered, -1, NULL))
            return FALSE;
    }

    JsonNode *root_node = json_parser_get_root (parser);
    if (root_node == NULL || !JSON_NODE_HOLDS_OBJECT (root_node))
        return FALSE;

    JsonObject *root = json_node_get_object (root_node);
    if (json_object_has_member (root, "smart_status") ||
        json_object_has_member (root, "ata_smart_attributes") ||
        json_object_has_member (root, "nvme_smart_health_information_log") ||
        json_object_has_member (root, "scsi_start_stop_cycle_counter")) {
        return TRUE;
    }

    gint exit_status = extract_exit_status_from_root (root);
    if (exit_status > 0 && !puls_smartctl_exit_status_is_fatal (exit_status)) {
        guint mask = (guint)(exit_status & 0xFF);
        if ((mask & (PULS_SMARTCTL_EXIT_DISK_FAILING |
                     PULS_SMARTCTL_EXIT_PREFAIL_WARN |
                     PULS_SMARTCTL_EXIT_ERROR_LOG |
                     PULS_SMARTCTL_EXIT_SELFTEST_ERR)) != 0 &&
            (json_object_has_member (root, "model_name") ||
             json_object_has_member (root, "serial_number"))) {
            return TRUE;
        }
    }

    return FALSE;
}

/**
 * puls_smartctl_decode_exit_status:
 * @exit_status: Raw `smartctl` exit code (`-1` if unavailable, `0..255` otherwise).
 * @out_info: (out): Caller-allocated #PulsSmartctlExitInfo to populate.
 *
 * Decodes smartmontools exit bitmasks:
 * - Bit 0 (`1`): Command line did not parse
 * - Bit 1 (`2`): Device open failed / standby power mode
 * - Bit 2 (`4`): Checksum or SMART command error
 * - Bit 3 (`8`): SMART status check returned DISK FAILING
 * - Bit 4 (`16`): Pre-fail attribute(s) <= threshold warning
 * - Bit 5 (`32`): Error log / past threshold warning
 * - Bit 6 (`64`): Self-test errors present
 */
void
puls_smartctl_decode_exit_status (gint                  exit_status,
                                  PulsSmartctlExitInfo *out_info)
{
    g_return_if_fail (out_info != NULL);

    memset (out_info, 0, sizeof (*out_info));
    if (exit_status < 0) {
        out_info->raw_status = -1;
        return;
    }

    guint mask = ((guint)exit_status) & 0xFFu;
    out_info->raw_status         = (gint)mask;
    out_info->mask               = mask;
    out_info->has_cmdline_error  = (mask & PULS_SMARTCTL_EXIT_CMDLINE) != 0;
    out_info->has_open_failed    = (mask & PULS_SMARTCTL_EXIT_OPEN_FAILED) != 0;
    out_info->has_checksum_error = (mask & PULS_SMARTCTL_EXIT_CHECKSUM) != 0;
    out_info->has_disk_failing   = (mask & PULS_SMARTCTL_EXIT_DISK_FAILING) != 0;
    out_info->has_prefail_warn   = (mask & PULS_SMARTCTL_EXIT_PREFAIL_WARN) != 0;
    out_info->has_error_log      = (mask & PULS_SMARTCTL_EXIT_ERROR_LOG) != 0;
    out_info->has_selftest_error = (mask & PULS_SMARTCTL_EXIT_SELFTEST_ERR) != 0;

    guint fatal_bits = PULS_SMARTCTL_EXIT_CMDLINE | PULS_SMARTCTL_EXIT_OPEN_FAILED;
    out_info->is_fatal = ((mask & fatal_bits) != 0 && (mask & ~fatal_bits) == 0);
}

/**
 * puls_smartctl_exit_status_is_fatal:
 * @exit_status: Raw `smartctl` exit code.
 *
 * Exit codes with health/log/checksum bits (e.g. `4`, `8`, `16`, `32`, `64`, `68`)
 * still produce parseable SMART JSON and are never treated as fatal.
 *
 * Returns: %TRUE only if @exit_status exclusively reports bit 0 or bit 1 errors.
 */
gboolean
puls_smartctl_exit_status_is_fatal (gint exit_status)
{
    PulsSmartctlExitInfo info;
    puls_smartctl_decode_exit_status (exit_status, &info);
    return info.is_fatal;
}

/**
 * puls_smartctl_format_exit_status:
 * @exit_status: Raw `smartctl` exit code (`-1` if unknown).
 *
 * Formats a human-readable summary of all active exit bitmask flags.
 *
 * Returns: (transfer full): Newly allocated description string.
 */
gchar *
puls_smartctl_format_exit_status (gint exit_status)
{
    if (exit_status < 0)
        return g_strdup ("Unknown");

    guint mask = ((guint)exit_status) & 0xFFu;
    if (mask == 0)
        return g_strdup ("OK (0)");

    static const struct {
        guint        bit;
        const gchar *label;
    } bit_labels[] = {
        { PULS_SMARTCTL_EXIT_CMDLINE,      "Command line error" },
        { PULS_SMARTCTL_EXIT_OPEN_FAILED,  "Device open failed" },
        { PULS_SMARTCTL_EXIT_CHECKSUM,     "Checksum/command error" },
        { PULS_SMARTCTL_EXIT_DISK_FAILING, "Disk failing" },
        { PULS_SMARTCTL_EXIT_PREFAIL_WARN, "Pre-fail warning" },
        { PULS_SMARTCTL_EXIT_ERROR_LOG,    "Error log entries" },
        { PULS_SMARTCTL_EXIT_SELFTEST_ERR, "Self-test errors" },
        { PULS_SMARTCTL_EXIT_RESERVED_B7,  "Self-test log bit 7" },
    };

    g_autoptr(GString) s = g_string_new (NULL);
    for (gsize i = 0; i < G_N_ELEMENTS (bit_labels); i++) {
        if ((mask & bit_labels[i].bit) != 0) {
            if (s->len > 0)
                g_string_append (s, ", ");
            g_string_append (s, bit_labels[i].label);
        }
    }

    g_string_append_printf (s, " (%u)", mask);
    return g_string_free (g_steal_pointer (&s), FALSE);
}

/**
 * puls_smart_parser_extract_exit_status:
 * @json_str: (nullable): Raw `smartctl -j` JSON string.
 *
 * Extracts `smartctl.exit_status` from @json_str without failing if SMART
 * telemetry sections are absent.
 *
 * Returns: Raw exit code (`0..255`), or `-1` if missing/invalid JSON.
 */
gint
puls_smart_parser_extract_exit_status (const gchar *json_str)
{
    if (json_str == NULL || *json_str == '\0')
        return -1;

    g_autoptr(JsonParser) parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, json_str, -1, NULL))
        return -1;

    JsonNode *root_node = json_parser_get_root (parser);
    if (root_node == NULL || !JSON_NODE_HOLDS_OBJECT (root_node))
        return -1;

    return extract_exit_status_from_root (json_node_get_object (root_node));
}

/**
 * puls_smart_resolve_usb_bridge_json:
 * @device_path: Block or controller device node path.
 * @bridge_info: (nullable): Sysfs USB bridge details for prioritizing `-d` flags.
 * @caps: (nullable): Installed `smartctl` capabilities for flag gating.
 * @initial_auto_json: (nullable): Output from an already-completed default `-a`
 *   probe, to avoid running default `AUTO` twice when the caller already tried it.
 * @probe_fn: Callback executing `smartctl` with a chosen #PulsSmartDeviceType.
 * @user_data: Opaque pointer forwarded to @probe_fn.
 * @out_resolved_type: (out) (optional): Winning #PulsSmartDeviceType.
 * @error: (out) (optional): Last error if all probes fail without usable JSON.
 *
 * Executes the ordered USB bridge `-d` fallback sequence until a probe returns
 * usable SMART JSON. If no candidate yields complete SMART telemetry, returns
 * the best non-empty raw JSON fallback (e.g. @initial_auto_json) so callers can
 * still report model/error status.
 *
 * Returns: (transfer full) (nullable): Raw SMART JSON string.
 */
gchar *
puls_smart_resolve_usb_bridge_json (const gchar             *device_path,
                                    const PulsUsbBridgeInfo *bridge_info,
                                    const PulsSmartctlCaps  *caps,
                                    const gchar             *initial_auto_json,
                                    PulsSmartProbeFunc       probe_fn,
                                    gpointer                 user_data,
                                    PulsSmartDeviceType     *out_resolved_type,
                                    GError                 **error)
{
    g_return_val_if_fail (device_path != NULL, NULL);
    g_return_val_if_fail (probe_fn != NULL, NULL);

    if (out_resolved_type != NULL)
        *out_resolved_type = PULS_SMART_DEVTYPE_AUTO;

    if (puls_smart_json_has_device_data (initial_auto_json))
        return g_strdup (initial_auto_json);

    PulsSmartDeviceType order[PULS_SMART_USB_PROBE_MAX_STEPS];
    guint n_steps = puls_smart_build_usb_probe_order (bridge_info, caps, order, G_N_ELEMENTS (order));

    g_autofree gchar *fallback_raw = (initial_auto_json && *initial_auto_json != '\0')
                                     ? g_strdup (initial_auto_json) : NULL;
    GError *last_err = NULL;

    for (guint i = 0; i < n_steps; i++) {
        PulsSmartDeviceType dev_type = order[i];

        if (dev_type == PULS_SMART_DEVTYPE_AUTO && initial_auto_json != NULL)
            continue;

        g_clear_error (&last_err);
        gchar *candidate_json = probe_fn (device_path, dev_type, user_data, &last_err);

        if (puls_smart_json_has_device_data (candidate_json)) {
            g_clear_error (&last_err);
            if (out_resolved_type != NULL)
                *out_resolved_type = dev_type;
            return candidate_json;
        }

        if (fallback_raw == NULL && candidate_json != NULL && *candidate_json != '\0')
            fallback_raw = g_steal_pointer (&candidate_json);
        else
            g_free (candidate_json);
    }

    if (fallback_raw != NULL) {
        g_clear_error (&last_err);
        return g_steal_pointer (&fallback_raw);
    }

    if (last_err != NULL)
        g_propagate_error (error, last_err);

    return NULL;
}
