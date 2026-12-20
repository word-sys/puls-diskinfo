/*
 * puls-disk-info-view.c
 *
 * Per-disk detail panel — shows all disk information sections.
 *
 * Copyright (C) 2026 Barın Güzeldemirci
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "puls-disk-info-view.h"
#include "puls-health-indicator.h"
#include "puls-temperature-widget.h"
#include "puls-smart-table.h"
#include "puls-settings.h"
#include "puls-utils.h"
#include "puls-benchmark.h"
#include "puls-io-graph.h"
#include "puls-temp-history.h"
#include "puls-surface-scan.h"
#include "puls-alert-manager.h"
#include "puls-smart-history.h"
#include "puls-i18n.h"
#include <adwaita.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>

struct _PulsDiskInfoView {
    GtkWidget parent_instance;

    GtkWidget *scrolled;
    GtkWidget *content_box;

    GtkWidget *identity_frame;
    GtkWidget *model_key_label;
    GtkWidget *mount_points_key_label;
    GtkWidget *model_label;
    GtkWidget *serial_label;
    GtkWidget *firmware_label;
    GtkWidget *interface_label;
    GtkWidget *capacity_label;
    GtkWidget *rotation_label;
    GtkWidget *rotation_rate_label;
    GtkWidget *device_path_label;
    GtkWidget *wear_level_label;
    GtkWidget *unsafe_shutdowns_label;
    GtkWidget *mount_points_label;
    GtkWidget *io_scheduler_label;
    GtkWidget *read_ahead_label;
    GtkWidget *write_cache_label;
    GtkWidget *trim_support_label;
    GtkWidget *features_label;
    GtkWidget *standard_label;
    GtkWidget *transfer_mode_label;
    GtkWidget *sector_size_label;
    GtkWidget *form_factor_label;

    GtkWidget *health_frame;
    GtkWidget *health_indicator;
    GtkWidget *temperature_widget;
    GtkWidget *power_hours_label;
    GtkWidget *power_cycles_label;
    GtkWidget *total_written_label;
    GtkWidget *total_read_label;

    GtkWidget *partitions_frame;
    GtkWidget *partitions_box;

    GtkWidget *diag_frame;
    GtkWidget *diag_box;
    GtkWidget *short_test_btn;
    GtkWidget *long_test_btn;
    GtkWidget *abort_test_btn;
    GtkWidget *test_status_label;
    GtkWidget *test_progress_bar;

    GtkWidget *bench_frame;
    GtkWidget *bench_box;
    GtkWidget *bench_runs_combo;
    GtkWidget *bench_size_combo;
    GtkWidget *bench_start_btn;
    GtkWidget *bench_stop_btn;
    GtkWidget *bench_progress_bar;
    GtkWidget *bench_status_label;
    GtkWidget *bench_read_labels[4];
    GtkWidget *bench_write_labels[4];
    GCancellable *bench_cancellable;
    gboolean bench_running;

    GtkWidget *smart_frame;
    GtkWidget *smart_table;

    GtkWidget *nvme_frame;
    GtkWidget *nvme_grid;
    GtkWidget *nvme_labels[14];

    GtkWidget *io_graph_frame;
    GtkWidget *io_graph;

    guint      live_timer_id;
    guint64    last_read_sectors;
    guint64    last_write_sectors;
    guint64    last_io_ticks;
    gint64     last_stat_time;
    gboolean   has_last_stats;

    gchar     *current_device;

    PulsTempHistory *temp_history;
    GtkWidget       *temp_stats_label;

    GtkWidget *buffer_size_label;
    GtkWidget *apm_label;
    GtkWidget *aam_label;
    GtkWidget *spin_up_label;
    GtkWidget *error_count_label;

    GtkWidget    *surface_frame;
    GtkWidget    *surface_status_label;
    GtkWidget    *surface_progress_bar;
    GtkWidget    *surface_start_btn;
    GtkWidget    *surface_stop_btn;
    GtkWidget    *surface_ok_label;
    GtkWidget    *surface_slow_label;
    GtkWidget    *surface_error_label;
    GCancellable *surface_cancellable;
    gboolean      surface_running;

    GtkWidget    *seek_frame;
    GtkWidget    *seek_avg_label;
    GtkWidget    *seek_min_label;
    GtkWidget    *seek_max_label;
    GtkWidget    *seek_start_btn;
    GtkWidget    *seek_status_label;
    GCancellable *seek_cancellable;

    GtkWidget    *fix_disk_btn;
    GtkWidget    *fix_disk_combo;
    GtkWidget    *fix_disk_status_label;
    gboolean      fix_disk_running;
};

G_DEFINE_TYPE (PulsDiskInfoView, puls_disk_info_view, GTK_TYPE_WIDGET)

static gchar *get_device_benchmark_dir (const gchar *device_path);

static void
add_info_row_to_grid (GtkWidget   *grid,
                      gint         col_left,
                      gint         row,
                      const gchar *label_text,
                      GtkWidget  **val_label_out)
{
    GtkWidget *label = gtk_label_new (label_text);
    gtk_widget_add_css_class (label, "info-key");
    gtk_label_set_xalign (GTK_LABEL (label), 0.0);
    gtk_grid_attach (GTK_GRID (grid), label, col_left, row, 1, 1);

    GtkWidget *value = gtk_label_new ("—");
    gtk_widget_add_css_class (value, "info-value");
    gtk_label_set_xalign (GTK_LABEL (value), 0.0);
    gtk_label_set_selectable (GTK_LABEL (value), TRUE);
    gtk_label_set_ellipsize (GTK_LABEL (value), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand (value, TRUE);
    gtk_grid_attach (GTK_GRID (grid), value, col_left + 1, row, 1, 1);

    g_object_set_data (G_OBJECT (value), "key-label", label);

    if (val_label_out)
        *val_label_out = value;
}

static void
set_row_visible (GtkWidget *val_label, gboolean visible)
{
    if (val_label) {
        gtk_widget_set_visible (val_label, visible);
        GtkWidget *key = g_object_get_data (G_OBJECT (val_label), "key-label");
        if (key) {
            gtk_widget_set_visible (key, visible);
        }
    }
}

static GtkWidget *
create_info_row (GtkWidget   *grid,
                 gint         row,
                 const gchar *label_text)
{
    GtkWidget *val = NULL;
    add_info_row_to_grid (grid, 0, row, label_text, &val);
    return val;
}

static GtkWidget *
create_section_frame (const gchar *title)
{
    GtkWidget *frame = gtk_frame_new (NULL);
    gtk_widget_add_css_class (frame, "card");
    gtk_widget_set_margin_bottom (frame, 12);

    GtkWidget *title_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *title_label = gtk_label_new (title);
    gtk_widget_add_css_class (title_label, "section-title");
    gtk_widget_set_margin_start (title_label, 16);
    gtk_widget_set_margin_top (title_label, 12);
    gtk_label_set_xalign (GTK_LABEL (title_label), 0.0);
    gtk_box_append (GTK_BOX (title_box), title_label);

    gtk_frame_set_label_widget (GTK_FRAME (frame), title_box);

    return frame;
}

static void
on_action_done (GObject *source G_GNUC_UNUSED, GAsyncResult *result, gpointer user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    GError *error = NULL;
    g_autofree gchar *output = puls_run_smartctl_action_finish (result, &error);

    if (error) {
        g_warning ("SMART test action failed: %s", error->message);
        gtk_label_set_text (GTK_LABEL (self->test_status_label), error->message);
        g_clear_error (&error);
    } else {
        gtk_label_set_text (GTK_LABEL (self->test_status_label), _(PULS_STR_TEST_ACCEPTED));
    }
}

static void
start_smart_self_test (PulsDiskInfoView *self,
                       const gchar      *action,
                       const gchar      *status_msg)
{
    if (self->current_device == NULL)
        return;

    g_autofree gchar *smart_target = puls_nvme_resolve_smart_target (self->current_device);
    gtk_label_set_text (GTK_LABEL (self->test_status_label), status_msg);
    puls_run_smartctl_action_async (smart_target ? smart_target : self->current_device,
                                    action, NULL, on_action_done, self);
}

static void
on_short_test_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    start_smart_self_test (self, "short", _(PULS_STR_TEST_STARTING_SHORT));
}

static void
on_long_test_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    start_smart_self_test (self, "long", _(PULS_STR_TEST_STARTING_LONG));
}

static void
on_abort_test_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    start_smart_self_test (self, "abort", _(PULS_STR_TEST_ABORTING));
}

typedef struct {
    PulsDiskInfoView *view;
    gchar            *partition;
} FixDiskData;

static void
fix_disk_data_free (FixDiskData *d)
{
    g_free (d->partition);
    g_free (d);
}

static void
fix_disk_thread (GTask *task G_GNUC_UNUSED,
                 gpointer source G_GNUC_UNUSED,
                 gpointer task_data,
                 GCancellable *cancellable G_GNUC_UNUSED)
{
    FixDiskData *d = task_data;
    gchar *result_msg = NULL;
    PulsLang lang = puls_i18n_get_lang ();
    GError *error = NULL;
    gint raw_status = 0;

    gboolean is_mounted = FALSE;
    FILE *mounts = fopen ("/proc/mounts", "r");
    if (mounts) {
        gchar line[512];
        while (fgets (line, sizeof (line), mounts)) {
            gsize plen = strlen (d->partition);
            if (g_str_has_prefix (line, d->partition) &&
                (line[plen] == ' ' || line[plen] == '\t')) {
                is_mounted = TRUE;
                break;
            }
        }
        fclose (mounts);
    }

    if (is_mounted) {
        gchar *umount_argv[] = { "pkexec", "umount", d->partition, NULL };
        gboolean ok = g_spawn_sync (NULL, umount_argv, NULL,
                                    G_SPAWN_SEARCH_PATH,
                                    NULL, NULL, NULL, NULL,
                                    &raw_status, &error);
        if (!ok || error || raw_status != 0) {
            result_msg = g_strdup_printf (
                lang == PULS_LANG_TR
                ? "Hata: Bölüm çıkarılamadı (%s). Lütfen manuel olarak çıkarın."
                : "Error: Could not unmount partition (%s). Please unmount manually first.",
                error ? error->message : d->partition);
            g_clear_error (&error);
            g_task_return_pointer (task, result_msg, g_free);
            return;
        }
        raw_status = 0;
    }

    g_autofree gchar *stdout_str = NULL;
    g_autofree gchar *stderr_str = NULL;
    gboolean ok = FALSE;

    {
        gchar *argv[] = { "pkexec", "ntfsfix", "-d", d->partition, NULL };
        ok = g_spawn_sync (NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                           NULL, NULL, &stdout_str, &stderr_str,
                           &raw_status, &error);
    }

    gint exit_code = WIFEXITED (raw_status) ? WEXITSTATUS (raw_status) : -1;

    if (exit_code != 0) {
        g_clear_error (&error);
        g_free (stdout_str); stdout_str = NULL;
        g_free (stderr_str); stderr_str = NULL;
        raw_status = 0;
        gchar *argv[] = { "pkexec", "fsck", "-a", d->partition, NULL };
        ok = g_spawn_sync (NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                           NULL, NULL, &stdout_str, &stderr_str,
                           &raw_status, &error);
        exit_code = WIFEXITED (raw_status) ? WEXITSTATUS (raw_status) : -1;
    }

    if (!ok || error) {
        result_msg = g_strdup (error ? error->message : "Tool failed to start");
        g_clear_error (&error);
        g_task_return_pointer (task, result_msg, g_free);
        return;
    }

    g_autofree gchar *detail = NULL;
    if (stdout_str && *stdout_str) {
        g_strstrip (stdout_str);
        detail = g_strdup (stdout_str);
    } else if (stderr_str && *stderr_str) {
        g_strstrip (stderr_str);
        detail = g_strdup (stderr_str);
    }

    const gchar *suffix = (detail && *detail) ? detail : NULL;

    if (exit_code == 0) {
        result_msg = suffix
            ? g_strdup (suffix)
            : g_strdup (lang == PULS_LANG_TR
                ? "İşlem tamamlandı." : "Operation completed successfully.");
    } else if (exit_code == 1) {
        result_msg = suffix
            ? g_strdup_printf (lang == PULS_LANG_TR
                ? "Hatalar düzeltildi.\n%s" : "Errors were corrected.\n%s", suffix)
            : g_strdup (lang == PULS_LANG_TR
                ? "Hatalar düzeltildi." : "Errors were corrected.");
    } else if (exit_code == 4) {
        result_msg = suffix
            ? g_strdup_printf (lang == PULS_LANG_TR
                ? "Uyarı: Bazı hatalar düzeltilemedi.\n%s"
                : "Warning: Some errors could not be fixed.\n%s", suffix)
            : g_strdup (lang == PULS_LANG_TR
                ? "Uyarı: Bazı hatalar düzeltilemedi."
                : "Warning: Some errors could not be fixed.");
    } else if (exit_code == 32) {
        result_msg = g_strdup (lang == PULS_LANG_TR
            ? "İzin reddedildi veya işlem iptal edildi."
            : "Permission denied or operation cancelled.");
    } else {
        result_msg = g_strdup_printf (lang == PULS_LANG_TR
            ? "Çıkış kodu: %d%s%s" : "Exit code: %d%s%s",
            exit_code, suffix ? "\n" : "", suffix ? suffix : "");
    }

    g_task_return_pointer (task, result_msg, g_free);
}

static void
fix_disk_done (GObject *source G_GNUC_UNUSED,
               GAsyncResult *result,
               gpointer user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    self->fix_disk_running = FALSE;
    gtk_widget_set_sensitive (self->fix_disk_btn, TRUE);
    gtk_widget_set_sensitive (self->fix_disk_combo, TRUE);

    gchar *msg = g_task_propagate_pointer (G_TASK (result), NULL);
    if (msg) {
        gtk_label_set_text (GTK_LABEL (self->fix_disk_status_label), msg);
        g_free (msg);
    }
}

static void
on_fix_disk_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->current_device == NULL || self->fix_disk_running)
        return;

    g_autofree gchar *part = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (self->fix_disk_combo));
    if (part == NULL || *part == '\0')
        return;

    self->fix_disk_running = TRUE;
    gtk_widget_set_sensitive (self->fix_disk_btn, FALSE);
    gtk_widget_set_sensitive (self->fix_disk_combo, FALSE);
    gtk_label_set_text (GTK_LABEL (self->fix_disk_status_label), _(PULS_STR_FIX_DISK_RUNNING));

    FixDiskData *d = g_new0 (FixDiskData, 1);
    d->view      = self;
    d->partition = g_strdup (part);

    GTask *task = g_task_new (NULL, NULL, fix_disk_done, self);
    g_task_set_task_data (task, d, (GDestroyNotify)fix_disk_data_free);
    g_task_run_in_thread (task, fix_disk_thread);
    g_object_unref (task);
}

static void
on_bench_progress (PulsBenchmarkTest test,
                   gboolean          is_write,
                   gdouble           progress,
                   gdouble           current_speed_mbs,
                   gpointer          user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    if (!self->bench_running)
        return;

    gint phase = (gint)test * 2 + (is_write ? 0 : 1);
    gdouble total_progress = ((gdouble)phase + progress) / 8.0;
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (self->bench_progress_bar), total_progress);

    const gchar *test_names[] = {
        "SEQ1M Q8T1",
        "SEQ1M Q1T1",
        "RND4K Q32T1",
        "RND4K Q1T1"
    };

    const gchar *rw_str = is_write ? _(PULS_STR_BENCH_WRITE) : _(PULS_STR_BENCH_READ);
    g_autofree gchar *status = g_strdup_printf (_(PULS_STR_BENCH_RUNNING),
                                                 test_names[test],
                                                 rw_str,
                                                 (gint)(progress * 100.0));
    gtk_label_set_text (GTK_LABEL (self->bench_status_label), status);

    g_autofree gchar *speed_str = g_strdup_printf ("%.2f", current_speed_mbs);
    if (is_write) {
        gtk_label_set_text (GTK_LABEL (self->bench_write_labels[test]), speed_str);
    } else {
        gtk_label_set_text (GTK_LABEL (self->bench_read_labels[test]), speed_str);
    }
}

static void
on_bench_finished (const PulsBenchmarkResult results[PULS_BENCHMARK_TEST_COUNT],
                   gboolean                  cancelled,
                   const gchar              *error_msg,
                   gpointer                  user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);

    self->bench_running = FALSE;
    gtk_widget_set_visible (self->bench_progress_bar, FALSE);

    gtk_widget_set_sensitive (self->bench_start_btn, TRUE);
    gtk_widget_set_sensitive (self->bench_runs_combo, TRUE);
    gtk_widget_set_sensitive (self->bench_size_combo, TRUE);
    gtk_widget_set_sensitive (self->bench_stop_btn, FALSE);

    if (cancelled) {
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), _(PULS_STR_BENCH_STOPPED));
    } else if (error_msg) {
        g_autofree gchar *status = g_strdup_printf (_(PULS_STR_BENCH_FAILED), error_msg);
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), status);
    } else {
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), _(PULS_STR_BENCH_COMPLETED));
        for (gint i = 0; i < PULS_BENCHMARK_TEST_COUNT; i++) {
            if (results[i].read_done) {
                g_autofree gchar *r_str = g_strdup_printf ("%.2f", results[i].read_mbs);
                gtk_label_set_text (GTK_LABEL (self->bench_read_labels[i]), r_str);
            } else {
                gtk_label_set_text (GTK_LABEL (self->bench_read_labels[i]), "—");
            }

            if (results[i].write_done) {
                g_autofree gchar *w_str = g_strdup_printf ("%.2f", results[i].write_mbs);
                gtk_label_set_text (GTK_LABEL (self->bench_write_labels[i]), w_str);
            } else {
                gtk_label_set_text (GTK_LABEL (self->bench_write_labels[i]), "—");
            }
        }
    }

    if (self->bench_cancellable) {
        g_clear_object (&self->bench_cancellable);
    }
}

static void
on_bench_start_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->current_device == NULL || self->bench_running)
        return;

    gchar *writeable_dir = get_device_benchmark_dir (self->current_device);
    if (writeable_dir == NULL) {
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), _(PULS_STR_BENCH_NO_PARTITION));
        return;
    }

    for (gint i = 0; i < 4; i++) {
        gtk_label_set_text (GTK_LABEL (self->bench_read_labels[i]), "—");
        gtk_label_set_text (GTK_LABEL (self->bench_write_labels[i]), "—");
    }

    self->bench_running = TRUE;
    gtk_widget_set_visible (self->bench_progress_bar, TRUE);
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (self->bench_progress_bar), 0.0);

    gtk_widget_set_sensitive (self->bench_start_btn, FALSE);
    gtk_widget_set_sensitive (self->bench_runs_combo, FALSE);
    gtk_widget_set_sensitive (self->bench_size_combo, FALSE);
    gtk_widget_set_sensitive (self->bench_stop_btn, TRUE);

    gtk_label_set_text (GTK_LABEL (self->bench_status_label), _(PULS_STR_BENCH_STARTING));

    const gchar *runs_str = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (self->bench_runs_combo));
    guint runs = runs_str ? atoi (runs_str) : 2;

    const gchar *size_str = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo));
    guint64 size_bytes = 64ULL * 1024ULL * 1024ULL;
    if (g_strcmp0 (size_str, "16 MiB") == 0) {
        size_bytes = 16ULL * 1024ULL * 1024ULL;
    } else if (g_strcmp0 (size_str, "64 MiB") == 0) {
        size_bytes = 64ULL * 1024ULL * 1024ULL;
    } else if (g_strcmp0 (size_str, "256 MiB") == 0) {
        size_bytes = 256ULL * 1024ULL * 1024ULL;
    } else if (g_strcmp0 (size_str, "512 MiB") == 0) {
        size_bytes = 512ULL * 1024ULL * 1024ULL;
    } else if (g_strcmp0 (size_str, "1 GiB") == 0) {
        size_bytes = 1024ULL * 1024ULL * 1024ULL;
    }

    self->bench_cancellable = g_cancellable_new ();
    puls_benchmark_run_async (writeable_dir, runs, size_bytes, on_bench_progress, on_bench_finished, self->bench_cancellable, self);

    g_free (writeable_dir);
}

static void
on_bench_stop_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->bench_running && self->bench_cancellable) {
        g_cancellable_cancel (self->bench_cancellable);
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), _(PULS_STR_BENCH_STOPPED));
        gtk_widget_set_sensitive (self->bench_stop_btn, FALSE);
    }
}

/* Read /sys/block/<dev>/stat and parse the key columns.
 * Returns FALSE if the file could not be read. */
static gboolean
read_sysfs_stat (const gchar *dev_base,
                 guint64     *out_read_sectors,
                 guint64     *out_write_sectors,
                 guint64     *out_io_ticks)
{
    g_autofree gchar *path = g_build_filename ("/sys/block", dev_base, "stat", NULL);
    g_autofree gchar *buf  = NULL;
    if (!g_file_get_contents (path, &buf, NULL, NULL))
        return FALSE;

    guint64 rd_ios, rd_merges, rd_sectors, rd_ticks;
    guint64 wr_ios, wr_merges, wr_sectors, wr_ticks;
    guint64 in_flight, io_ticks, time_in_queue;

    int n = sscanf (buf,
        "%" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
        " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
        " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
        " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
        " %" G_GUINT64_FORMAT " %" G_GUINT64_FORMAT
        " %" G_GUINT64_FORMAT,
        &rd_ios, &rd_merges, &rd_sectors, &rd_ticks,
        &wr_ios, &wr_merges, &wr_sectors, &wr_ticks,
        &in_flight, &io_ticks, &time_in_queue);

    if (n < 11)
        return FALSE;

    *out_read_sectors  = rd_sectors;
    *out_write_sectors = wr_sectors;
    *out_io_ticks      = io_ticks;
    return TRUE;
}

static gboolean
live_timer_func (gpointer user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);

    if (self->current_device == NULL)
        return G_SOURCE_REMOVE;

    const gchar *dev_base = strrchr (self->current_device, '/');
    dev_base = dev_base ? dev_base + 1 : self->current_device;

    guint64 rd_sectors = 0, wr_sectors = 0, io_ticks = 0;
    if (!read_sysfs_stat (dev_base, &rd_sectors, &wr_sectors, &io_ticks)) {
        self->live_timer_id = 0;
        return G_SOURCE_REMOVE;
    }

    gint64 now = g_get_monotonic_time ();

    if (self->has_last_stats) {
        double elapsed_sec = (now - self->last_stat_time) / 1e6;
        if (elapsed_sec > 0.01) {
            double rd_bps = (double)(rd_sectors - self->last_read_sectors) * 512.0 / elapsed_sec;
            double wr_bps = (double)(wr_sectors - self->last_write_sectors) * 512.0 / elapsed_sec;

            double elapsed_ms = elapsed_sec * 1000.0;
            double active_pct = 0.0;
            if (elapsed_ms > 0.0) {
                guint64 tick_delta = (io_ticks >= self->last_io_ticks)
                                     ? io_ticks - self->last_io_ticks
                                     : 0;
                active_pct = (double)tick_delta / elapsed_ms * 100.0;
                active_pct = CLAMP (active_pct, 0.0, 100.0);
            }

            puls_io_graph_add_data (PULS_IO_GRAPH (self->io_graph),
                                    MAX (rd_bps, 0.0),
                                    MAX (wr_bps, 0.0),
                                    active_pct);
        }
    }

    self->last_read_sectors  = rd_sectors;
    self->last_write_sectors = wr_sectors;
    self->last_io_ticks      = io_ticks;
    self->last_stat_time     = now;
    self->has_last_stats     = TRUE;

    return G_SOURCE_CONTINUE;
}

static void
on_surface_progress (guint64 scanned, guint64 total,
                     guint64 lba G_GNUC_UNUSED,
                     PulsSectorState state G_GNUC_UNUSED,
                     gpointer user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    if (!self->surface_running) return;
    gdouble frac = (total > 0) ? (gdouble)scanned / (gdouble)total : 0.0;
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (self->surface_progress_bar), frac);
    g_autofree gchar *status = g_strdup_printf (
        _(PULS_STR_SURFACE_SCANNING),
        scanned, total, frac * 100.0);
    gtk_label_set_text (GTK_LABEL (self->surface_status_label), status);
}

static void
on_surface_finished (const PulsSurfaceScanResult *result,
                     gboolean                     cancelled,
                     const gchar                 *error_msg,
                     gpointer                     user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    self->surface_running = FALSE;
    gtk_widget_set_sensitive (self->surface_start_btn, TRUE);
    gtk_widget_set_sensitive (self->surface_stop_btn, FALSE);
    gtk_widget_set_visible   (self->surface_progress_bar, FALSE);
    g_clear_object (&self->surface_cancellable);

    if (cancelled) {
        gtk_label_set_text (GTK_LABEL (self->surface_status_label), _(PULS_STR_BENCH_STOPPED));
        return;
    }
    if (error_msg) {
        g_autofree gchar *msg = g_strdup_printf (_(PULS_STR_SURFACE_ERROR_FMT), error_msg);
        gtk_label_set_text (GTK_LABEL (self->surface_status_label), msg);
        return;
    }

    g_autofree gchar *summary = g_strdup_printf (
        _(PULS_STR_SURFACE_COMPLETE),
        result->sectors_scanned);
    gtk_label_set_text (GTK_LABEL (self->surface_status_label), summary);

    g_autofree gchar *ok_str   = g_strdup_printf (_(PULS_STR_SURFACE_OK_FMT), result->sectors_ok);
    g_autofree gchar *slow_str = g_strdup_printf (_(PULS_STR_SURFACE_SLOW_FMT), result->sectors_slow);
    g_autofree gchar *err_str  = g_strdup_printf (_(PULS_STR_SURFACE_ERROR_COUNT_FMT), result->sectors_error);
    gtk_label_set_text (GTK_LABEL (self->surface_ok_label),    ok_str);
    gtk_label_set_text (GTK_LABEL (self->surface_slow_label),  slow_str);
    gtk_label_set_text (GTK_LABEL (self->surface_error_label), err_str);
}

static void
on_surface_confirm_response (GtkDialog *dialog, gint response_id, gpointer user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    gtk_window_destroy (GTK_WINDOW (dialog));

    if (response_id != GTK_RESPONSE_OK)
        return;
    if (self->current_device == NULL)
        return;

    self->surface_running = TRUE;
    gtk_widget_set_sensitive (self->surface_start_btn, FALSE);
    gtk_widget_set_sensitive (self->surface_stop_btn,  TRUE);
    gtk_widget_set_visible   (self->surface_progress_bar, TRUE);
    gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (self->surface_progress_bar), 0.0);
    gtk_label_set_text (GTK_LABEL (self->surface_status_label), "Starting surface scan…");

    g_clear_object (&self->surface_cancellable);
    self->surface_cancellable = g_cancellable_new ();
    puls_surface_scan_run_async (self->current_device,
                                 self->surface_cancellable,
                                 on_surface_progress,
                                 on_surface_finished,
                                 self);
}

static void
on_surface_start_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->surface_running || self->current_device == NULL) return;

    GtkWidget *dialog = gtk_message_dialog_new (
        GTK_WINDOW (gtk_widget_get_root (GTK_WIDGET (self))),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE,
        "%s", _(PULS_STR_SURFACE_CONFIRM_TITLE)
    );
    gtk_message_dialog_format_secondary_text (
        GTK_MESSAGE_DIALOG (dialog),
        "%s", _(PULS_STR_SURFACE_CONFIRM_MSG)
    );
    gtk_dialog_add_button (GTK_DIALOG (dialog), _(PULS_STR_REPORT_CANCEL_BTN), GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button (GTK_DIALOG (dialog), _(PULS_STR_BTN_START_SURFACE), GTK_RESPONSE_OK);
    gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
    g_signal_connect (dialog, "response",
                      G_CALLBACK (on_surface_confirm_response), self);
    gtk_window_present (GTK_WINDOW (dialog));
}

static void
on_surface_stop_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->surface_running && self->surface_cancellable)
        g_cancellable_cancel (self->surface_cancellable);
}

static void
on_seek_finished (const PulsSeekLatencyResult *result,
                  gboolean                     cancelled,
                  const gchar                 *error_msg,
                  gpointer                     user_data)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (user_data);
    gtk_widget_set_sensitive (self->seek_start_btn, TRUE);
    g_clear_object (&self->seek_cancellable);

    if (cancelled) {
        gtk_label_set_text (GTK_LABEL (self->seek_status_label), _(PULS_STR_BENCH_STOPPED));
        return;
    }
    if (error_msg) {
        gtk_label_set_text (GTK_LABEL (self->seek_status_label), error_msg);
        return;
    }
    if (!result->done || result->samples == 0) {
        gtk_label_set_text (GTK_LABEL (self->seek_status_label), "No data collected.");
        return;
    }

    g_autofree gchar *avg = g_strdup_printf ("%.2f ms", result->avg_ms);
    g_autofree gchar *mn  = g_strdup_printf ("%.2f ms", result->min_ms);
    g_autofree gchar *mx  = g_strdup_printf ("%.2f ms", result->max_ms);
    gtk_label_set_text (GTK_LABEL (self->seek_avg_label), avg);
    gtk_label_set_text (GTK_LABEL (self->seek_min_label), mn);
    gtk_label_set_text (GTK_LABEL (self->seek_max_label), mx);

    g_autofree gchar *status = g_strdup_printf (
        _(PULS_STR_SEEK_COMPLETE), result->samples);
    gtk_label_set_text (GTK_LABEL (self->seek_status_label), status);
}

static void
on_seek_start_clicked (GtkButton *btn G_GNUC_UNUSED, PulsDiskInfoView *self)
{
    if (self->current_device == NULL) return;
    gtk_widget_set_sensitive (self->seek_start_btn, FALSE);
    gtk_label_set_text (GTK_LABEL (self->seek_status_label), "Measuring seek latency…");
    g_clear_object (&self->seek_cancellable);
    self->seek_cancellable = g_cancellable_new ();
    puls_benchmark_seek_async (self->current_device, 200,
                               self->seek_cancellable,
                               on_seek_finished, self);
}

static void
puls_disk_info_view_finalize (GObject *object)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (object);
    g_free (self->current_device);
    if (self->bench_cancellable) {
        g_cancellable_cancel (self->bench_cancellable);
        g_clear_object (&self->bench_cancellable);
    }
    if (self->surface_cancellable) {
        g_cancellable_cancel (self->surface_cancellable);
        g_clear_object (&self->surface_cancellable);
    }
    if (self->seek_cancellable) {
        g_cancellable_cancel (self->seek_cancellable);
        g_clear_object (&self->seek_cancellable);
    }
    g_clear_object (&self->temp_history);
    if (self->live_timer_id != 0) {
        g_source_remove (self->live_timer_id);
        self->live_timer_id = 0;
    }
    G_OBJECT_CLASS (puls_disk_info_view_parent_class)->finalize (object);
}

static void
puls_disk_info_view_dispose (GObject *object)
{
    PulsDiskInfoView *self = PULS_DISK_INFO_VIEW (object);
    if (self->live_timer_id != 0) {
        g_source_remove (self->live_timer_id);
        self->live_timer_id = 0;
    }
    g_clear_pointer (&self->scrolled, gtk_widget_unparent);
    G_OBJECT_CLASS (puls_disk_info_view_parent_class)->dispose (object);
}

static void
puls_disk_info_view_class_init (PulsDiskInfoViewClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->dispose = puls_disk_info_view_dispose;
    object_class->finalize = puls_disk_info_view_finalize;

    gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name (widget_class, "disk-info-view");
}

static void
puls_disk_info_view_init (PulsDiskInfoView *self)
{
    self->current_device      = NULL;
    self->live_timer_id       = 0;
    self->has_last_stats      = FALSE;
    self->surface_running     = FALSE;
    self->surface_cancellable = NULL;
    self->seek_cancellable    = NULL;
    self->temp_history        = puls_temp_history_new ();

    self->scrolled = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (self->scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_parent (self->scrolled, GTK_WIDGET (self));

    self->content_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class (self->content_box, "info-content");
    gtk_widget_set_margin_start (self->content_box, 16);
    gtk_widget_set_margin_end (self->content_box, 16);
    gtk_widget_set_margin_top (self->content_box, 12);
    gtk_widget_set_margin_bottom (self->content_box, 12);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (self->scrolled),
                                  self->content_box);

    GtkWidget *top_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append (GTK_BOX (self->content_box), top_row);

    GtkWidget *left_column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_size_request (left_column, 260, -1);
    gtk_box_append (GTK_BOX (top_row), left_column);

    GtkWidget *right_column = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_hexpand (right_column, TRUE);
    gtk_box_append (GTK_BOX (top_row), right_column);

    self->health_frame = create_section_frame (_(PULS_STR_SECTION_HEALTH));
    gtk_box_append (GTK_BOX (left_column), self->health_frame);

    GtkWidget *health_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start (health_box, 12);
    gtk_widget_set_margin_end (health_box, 12);
    gtk_widget_set_margin_top (health_box, 8);
    gtk_widget_set_margin_bottom (health_box, 8);
    gtk_frame_set_child (GTK_FRAME (self->health_frame), health_box);

    self->health_indicator = puls_health_indicator_new ();
    gtk_widget_set_size_request (self->health_indicator, -1, 70);
    gtk_box_append (GTK_BOX (health_box), self->health_indicator);

    self->temperature_widget = puls_temperature_widget_new ();
    gtk_box_append (GTK_BOX (health_box), self->temperature_widget);

    self->temp_stats_label = gtk_label_new (_(PULS_STR_TEMP_MIN_MAX_AVG));
    gtk_widget_add_css_class (self->temp_stats_label, "temp-range");
    gtk_widget_set_halign (self->temp_stats_label, GTK_ALIGN_START);
    gtk_box_append (GTK_BOX (health_box), self->temp_stats_label);

    self->identity_frame = create_section_frame (_(PULS_STR_SECTION_DRIVE_INFO));
    gtk_box_append (GTK_BOX (right_column), self->identity_frame);

    GtkWidget *id_grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (id_grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (id_grid), 16);
    gtk_widget_set_margin_start (id_grid, 12);
    gtk_widget_set_margin_end (id_grid, 12);
    gtk_widget_set_margin_top (id_grid, 8);
    gtk_widget_set_margin_bottom (id_grid, 8);
    gtk_frame_set_child (GTK_FRAME (self->identity_frame), id_grid);

    self->model_key_label = gtk_label_new (_(PULS_STR_FIELD_MODEL));
    gtk_widget_add_css_class (self->model_key_label, "info-key");
    gtk_label_set_xalign (GTK_LABEL (self->model_key_label), 0.0);
    gtk_grid_attach (GTK_GRID (id_grid), self->model_key_label, 0, 0, 1, 1);

    self->model_label = gtk_label_new ("—");
    gtk_widget_add_css_class (self->model_label, "info-value");
    gtk_label_set_xalign (GTK_LABEL (self->model_label), 0.0);
    gtk_label_set_selectable (GTK_LABEL (self->model_label), TRUE);
    gtk_label_set_ellipsize (GTK_LABEL (self->model_label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand (self->model_label, TRUE);
    gtk_grid_attach (GTK_GRID (id_grid), self->model_label, 1, 0, 3, 1);

    add_info_row_to_grid (id_grid, 0, 1, _(PULS_STR_FIELD_FIRMWARE), &self->firmware_label);
    add_info_row_to_grid (id_grid, 2, 1, _(PULS_STR_FIELD_SERIAL), &self->serial_label);
    add_info_row_to_grid (id_grid, 0, 2, _(PULS_STR_FIELD_INTERFACE), &self->interface_label);
    add_info_row_to_grid (id_grid, 2, 2, _(PULS_STR_FIELD_TRANSFER_MODE), &self->transfer_mode_label);
    add_info_row_to_grid (id_grid, 0, 3, _(PULS_STR_FIELD_STANDARD), &self->standard_label);
    add_info_row_to_grid (id_grid, 2, 3, _(PULS_STR_FIELD_CAPACITY), &self->capacity_label);
    add_info_row_to_grid (id_grid, 0, 4, _(PULS_STR_FIELD_TYPE), &self->rotation_label);
    add_info_row_to_grid (id_grid, 2, 4, _(PULS_STR_FIELD_FEATURES), &self->features_label);
    add_info_row_to_grid (id_grid, 0, 5, _(PULS_STR_FIELD_POWER_HOURS), &self->power_hours_label);
    add_info_row_to_grid (id_grid, 2, 5, _(PULS_STR_FIELD_POWER_CYCLES), &self->power_cycles_label);
    add_info_row_to_grid (id_grid, 0, 6, _(PULS_STR_FIELD_TOTAL_READS), &self->total_read_label);
    add_info_row_to_grid (id_grid, 2, 6, _(PULS_STR_FIELD_TOTAL_WRITES), &self->total_written_label);
    add_info_row_to_grid (id_grid, 0, 7, _(PULS_STR_FIELD_SECTOR_SIZE), &self->sector_size_label);
    add_info_row_to_grid (id_grid, 2, 7, _(PULS_STR_FIELD_FORM_FACTOR), &self->form_factor_label);
    add_info_row_to_grid (id_grid, 0, 8, _(PULS_STR_FIELD_ROTATION_RATE), &self->rotation_rate_label);
    add_info_row_to_grid (id_grid, 2, 8, _(PULS_STR_FIELD_DEVICE_PATH), &self->device_path_label);
    add_info_row_to_grid (id_grid, 0, 9, _(PULS_STR_FIELD_WEAR_LEVEL), &self->wear_level_label);
    add_info_row_to_grid (id_grid, 2, 9, _(PULS_STR_FIELD_UNSAFE_SHUTDOWNS), &self->unsafe_shutdowns_label);

    self->mount_points_key_label = gtk_label_new (_(PULS_STR_FIELD_MOUNT_POINTS));
    gtk_widget_add_css_class (self->mount_points_key_label, "info-key");
    gtk_label_set_xalign (GTK_LABEL (self->mount_points_key_label), 0.0);
    gtk_grid_attach (GTK_GRID (id_grid), self->mount_points_key_label, 0, 10, 1, 1);

    self->mount_points_label = gtk_label_new ("—");
    gtk_widget_add_css_class (self->mount_points_label, "info-value");
    gtk_label_set_xalign (GTK_LABEL (self->mount_points_label), 0.0);
    gtk_label_set_selectable (GTK_LABEL (self->mount_points_label), TRUE);
    gtk_label_set_ellipsize (GTK_LABEL (self->mount_points_label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand (self->mount_points_label, TRUE);
    gtk_grid_attach (GTK_GRID (id_grid), self->mount_points_label, 1, 10, 3, 1);

    add_info_row_to_grid (id_grid, 0, 11, _(PULS_STR_FIELD_IO_SCHEDULER), &self->io_scheduler_label);
    add_info_row_to_grid (id_grid, 2, 11, _(PULS_STR_FIELD_READ_AHEAD), &self->read_ahead_label);
    add_info_row_to_grid (id_grid, 0, 12, _(PULS_STR_FIELD_WRITE_CACHE), &self->write_cache_label);
    add_info_row_to_grid (id_grid, 2, 12, _(PULS_STR_FIELD_TRIM_SUPPORT), &self->trim_support_label);

    self->partitions_frame = create_section_frame (_(PULS_STR_SECTION_PARTITIONS));
    gtk_box_append (GTK_BOX (self->content_box), self->partitions_frame);

    self->partitions_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start (self->partitions_box, 16);
    gtk_widget_set_margin_end (self->partitions_box, 16);
    gtk_widget_set_margin_top (self->partitions_box, 12);
    gtk_widget_set_margin_bottom (self->partitions_box, 12);
    gtk_frame_set_child (GTK_FRAME (self->partitions_frame), self->partitions_box);

    self->diag_frame = create_section_frame (_(PULS_STR_SECTION_DIAGNOSTICS));
    gtk_box_append (GTK_BOX (left_column), self->diag_frame);

    self->diag_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start (self->diag_box, 16);
    gtk_widget_set_margin_end (self->diag_box, 16);
    gtk_widget_set_margin_top (self->diag_box, 12);
    gtk_widget_set_margin_bottom (self->diag_box, 12);
    gtk_frame_set_child (GTK_FRAME (self->diag_frame), self->diag_box);

    GtkWidget *btn_row = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append (GTK_BOX (self->diag_box), btn_row);

    self->short_test_btn = gtk_button_new_with_label (_(PULS_STR_BTN_SHORT_TEST));
    gtk_widget_add_css_class (self->short_test_btn, "suggested-action");
    g_signal_connect (self->short_test_btn, "clicked", G_CALLBACK (on_short_test_clicked), self);
    gtk_box_append (GTK_BOX (btn_row), self->short_test_btn);

    self->long_test_btn = gtk_button_new_with_label (_(PULS_STR_BTN_LONG_TEST));
    g_signal_connect (self->long_test_btn, "clicked", G_CALLBACK (on_long_test_clicked), self);
    gtk_box_append (GTK_BOX (btn_row), self->long_test_btn);

    self->abort_test_btn = gtk_button_new_with_label (_(PULS_STR_BTN_ABORT_TEST));
    gtk_widget_add_css_class (self->abort_test_btn, "destructive-action");
    g_signal_connect (self->abort_test_btn, "clicked", G_CALLBACK (on_abort_test_clicked), self);
    gtk_box_append (GTK_BOX (btn_row), self->abort_test_btn);

    self->test_status_label = gtk_label_new (_(PULS_STR_TEST_NO_RUNNING));
    gtk_widget_add_css_class (self->test_status_label, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (self->test_status_label), 0.0);
    gtk_box_append (GTK_BOX (self->diag_box), self->test_status_label);

    self->test_progress_bar = gtk_progress_bar_new ();
    gtk_widget_set_visible (self->test_progress_bar, FALSE);
    gtk_box_append (GTK_BOX (self->diag_box), self->test_progress_bar);

    GtkWidget *sep = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_margin_top (sep, 4);
    gtk_widget_set_margin_bottom (sep, 4);
    gtk_box_append (GTK_BOX (self->diag_box), sep);

    GtkWidget *fix_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append (GTK_BOX (self->diag_box), fix_row);

    self->fix_disk_combo = gtk_combo_box_text_new ();
    gtk_widget_set_hexpand (self->fix_disk_combo, TRUE);
    gtk_box_append (GTK_BOX (fix_row), self->fix_disk_combo);

    self->fix_disk_btn = gtk_button_new_with_label (_(PULS_STR_BTN_FIX_DISK));
    g_signal_connect (self->fix_disk_btn, "clicked", G_CALLBACK (on_fix_disk_clicked), self);
    gtk_box_append (GTK_BOX (fix_row), self->fix_disk_btn);

    self->fix_disk_status_label = gtk_label_new ("");
    gtk_widget_add_css_class (self->fix_disk_status_label, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (self->fix_disk_status_label), 0.0);
    gtk_label_set_wrap (GTK_LABEL (self->fix_disk_status_label), TRUE);
    gtk_box_append (GTK_BOX (self->diag_box), self->fix_disk_status_label);

    /* Real-Time Disk Activity */
    self->io_graph_frame = create_section_frame (_(PULS_STR_SECTION_IO_ACTIVITY));
    gtk_box_append (GTK_BOX (right_column), self->io_graph_frame);

    self->io_graph = puls_io_graph_new ();
    gtk_widget_set_size_request (self->io_graph, -1, 180);
    gtk_widget_set_margin_start  (self->io_graph, 8);
    gtk_widget_set_margin_end    (self->io_graph, 8);
    gtk_widget_set_margin_top    (self->io_graph, 8);
    gtk_widget_set_margin_bottom (self->io_graph, 8);
    gtk_frame_set_child (GTK_FRAME (self->io_graph_frame), self->io_graph);

    self->bench_frame = create_section_frame (_(PULS_STR_SECTION_BENCHMARK));
    gtk_box_append (GTK_BOX (right_column), self->bench_frame);

    self->bench_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start (self->bench_box, 16);
    gtk_widget_set_margin_end (self->bench_box, 16);
    gtk_widget_set_margin_top (self->bench_box, 12);
    gtk_widget_set_margin_bottom (self->bench_box, 12);
    gtk_frame_set_child (GTK_FRAME (self->bench_frame), self->bench_box);

    GtkWidget *ctrl_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append (GTK_BOX (self->bench_box), ctrl_row);

    GtkWidget *runs_lbl = gtk_label_new (_(PULS_STR_BENCH_RUNS));
    gtk_widget_add_css_class (runs_lbl, "bold");
    gtk_box_append (GTK_BOX (ctrl_row), runs_lbl);

    self->bench_runs_combo = gtk_combo_box_text_new ();
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_runs_combo), "1");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_runs_combo), "2");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_runs_combo), "3");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_runs_combo), "5");
    gtk_combo_box_set_active (GTK_COMBO_BOX (self->bench_runs_combo), 1);
    gtk_box_append (GTK_BOX (ctrl_row), self->bench_runs_combo);

    GtkWidget *size_lbl = gtk_label_new (_(PULS_STR_BENCH_TEST_SIZE));
    gtk_widget_add_css_class (size_lbl, "bold");
    gtk_box_append (GTK_BOX (ctrl_row), size_lbl);

    self->bench_size_combo = gtk_combo_box_text_new ();
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo), "16 MiB");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo), "64 MiB");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo), "256 MiB");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo), "512 MiB");
    gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->bench_size_combo), "1 GiB");
    gtk_combo_box_set_active (GTK_COMBO_BOX (self->bench_size_combo), 1);
    gtk_box_append (GTK_BOX (ctrl_row), self->bench_size_combo);

    self->bench_start_btn = gtk_button_new_with_label (_(PULS_STR_BTN_START_BENCH));
    gtk_widget_add_css_class (self->bench_start_btn, "suggested-action");
    gtk_box_append (GTK_BOX (ctrl_row), self->bench_start_btn);

    self->bench_stop_btn = gtk_button_new_with_label (_(PULS_STR_BTN_STOP_BENCH));
    gtk_widget_add_css_class (self->bench_stop_btn, "destructive-action");
    gtk_widget_set_sensitive (self->bench_stop_btn, FALSE);
    gtk_box_append (GTK_BOX (ctrl_row), self->bench_stop_btn);

    GtkWidget *b_grid = gtk_grid_new ();
    gtk_widget_add_css_class (b_grid, "bench-grid");
    gtk_grid_set_row_spacing (GTK_GRID (b_grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (b_grid), 24);
    gtk_box_append (GTK_BOX (self->bench_box), b_grid);

    GtkWidget *hdr_test = gtk_label_new (_(PULS_STR_BENCH_HDR_TEST));
    gtk_widget_add_css_class (hdr_test, "bench-header");
    gtk_label_set_xalign (GTK_LABEL (hdr_test), 0.0);
    gtk_grid_attach (GTK_GRID (b_grid), hdr_test, 0, 0, 1, 1);

    GtkWidget *hdr_read = gtk_label_new (_(PULS_STR_BENCH_HDR_READ));
    gtk_widget_add_css_class (hdr_read, "bench-header");
    gtk_label_set_xalign (GTK_LABEL (hdr_read), 1.0);
    gtk_grid_attach (GTK_GRID (b_grid), hdr_read, 1, 0, 1, 1);

    GtkWidget *hdr_write = gtk_label_new (_(PULS_STR_BENCH_HDR_WRITE));
    gtk_widget_add_css_class (hdr_write, "bench-header");
    gtk_label_set_xalign (GTK_LABEL (hdr_write), 1.0);
    gtk_grid_attach (GTK_GRID (b_grid), hdr_write, 2, 0, 1, 1);

    const gchar *bench_test_names[] = {
        "SEQ1M Q8T1",
        "SEQ1M Q1T1",
        "RND4K Q32T1",
        "RND4K Q1T1"
    };

    for (gint i = 0; i < 4; i++) {
        GtkWidget *t_lbl = gtk_label_new (bench_test_names[i]);
        gtk_widget_add_css_class (t_lbl, "bench-test-name");
        gtk_label_set_xalign (GTK_LABEL (t_lbl), 0.0);
        gtk_grid_attach (GTK_GRID (b_grid), t_lbl, 0, i + 1, 1, 1);

        self->bench_read_labels[i] = gtk_label_new ("—");
        gtk_widget_add_css_class (self->bench_read_labels[i], "bench-val");
        gtk_widget_add_css_class (self->bench_read_labels[i], "bench-read-val");
        gtk_label_set_xalign (GTK_LABEL (self->bench_read_labels[i]), 1.0);
        gtk_grid_attach (GTK_GRID (b_grid), self->bench_read_labels[i], 1, i + 1, 1, 1);

        self->bench_write_labels[i] = gtk_label_new ("—");
        gtk_widget_add_css_class (self->bench_write_labels[i], "bench-val");
        gtk_widget_add_css_class (self->bench_write_labels[i], "bench-write-val");
        gtk_label_set_xalign (GTK_LABEL (self->bench_write_labels[i]), 1.0);
        gtk_grid_attach (GTK_GRID (b_grid), self->bench_write_labels[i], 2, i + 1, 1, 1);
    }

    self->bench_status_label = gtk_label_new (_(PULS_STR_BENCH_READY));
    gtk_widget_add_css_class (self->bench_status_label, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (self->bench_status_label), 0.0);
    gtk_box_append (GTK_BOX (self->bench_box), self->bench_status_label);

    self->bench_progress_bar = gtk_progress_bar_new ();
    gtk_widget_set_visible (self->bench_progress_bar, FALSE);
    gtk_box_append (GTK_BOX (self->bench_box), self->bench_progress_bar);

    self->bench_running = FALSE;
    self->bench_cancellable = NULL;

    g_signal_connect (self->bench_start_btn, "clicked", G_CALLBACK (on_bench_start_clicked), self);
    g_signal_connect (self->bench_stop_btn, "clicked", G_CALLBACK (on_bench_stop_clicked), self);

    self->smart_frame = create_section_frame (_(PULS_STR_SECTION_SMART));
    gtk_box_append (GTK_BOX (self->content_box), self->smart_frame);

    GtkWidget *smart_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_start (smart_box, 8);
    gtk_widget_set_margin_end (smart_box, 8);
    gtk_widget_set_margin_top (smart_box, 8);
    gtk_widget_set_margin_bottom (smart_box, 8);
    gtk_frame_set_child (GTK_FRAME (self->smart_frame), smart_box);

    self->smart_table = puls_smart_table_new ();
    gtk_widget_set_vexpand (self->smart_table, FALSE);
    gtk_box_append (GTK_BOX (smart_box), self->smart_table);

    self->nvme_frame = create_section_frame (_(PULS_STR_SECTION_NVME));
    gtk_box_append (GTK_BOX (self->content_box), self->nvme_frame);
    gtk_widget_set_visible (self->nvme_frame, FALSE);

    self->nvme_grid = gtk_grid_new ();
    gtk_grid_set_row_spacing (GTK_GRID (self->nvme_grid), 6);
    gtk_grid_set_column_spacing (GTK_GRID (self->nvme_grid), 16);
    gtk_widget_set_margin_start (self->nvme_grid, 16);
    gtk_widget_set_margin_end (self->nvme_grid, 16);
    gtk_widget_set_margin_top (self->nvme_grid, 12);
    gtk_widget_set_margin_bottom (self->nvme_grid, 12);
    gtk_frame_set_child (GTK_FRAME (self->nvme_frame), self->nvme_grid);

    const gchar *nvme_fields[] = {
        _(PULS_STR_NVME_CRITICAL_WARNING),
        _(PULS_STR_NVME_AVAIL_SPARE),
        _(PULS_STR_NVME_AVAIL_SPARE_THRESH),
        _(PULS_STR_NVME_PCT_USED),
        _(PULS_STR_NVME_DATA_UNITS_READ),
        _(PULS_STR_NVME_DATA_UNITS_WRITTEN),
        _(PULS_STR_NVME_HOST_READ_CMDS),
        _(PULS_STR_NVME_HOST_WRITE_CMDS),
        _(PULS_STR_NVME_CTRL_BUSY_TIME),
        _(PULS_STR_NVME_POWER_CYCLES),
        _(PULS_STR_NVME_POWER_ON_HOURS),
        _(PULS_STR_NVME_UNSAFE_SHUTDOWNS),
        _(PULS_STR_NVME_MEDIA_ERRORS),
        _(PULS_STR_NVME_ERROR_LOG_ENTRIES),
    };

    for (gint i = 0; i < 14; i++) {
        self->nvme_labels[i] = create_info_row (self->nvme_grid, i, nvme_fields[i]);
    }

    add_info_row_to_grid (id_grid, 0, 13, _(PULS_STR_FIELD_BUFFER_SIZE), &self->buffer_size_label);
    add_info_row_to_grid (id_grid, 2, 13, _(PULS_STR_FIELD_ERROR_COUNT), &self->error_count_label);
    add_info_row_to_grid (id_grid, 0, 14, _(PULS_STR_FIELD_APM_LEVEL), &self->apm_label);
    add_info_row_to_grid (id_grid, 2, 14, _(PULS_STR_FIELD_AAM_LEVEL), &self->aam_label);
    add_info_row_to_grid (id_grid, 0, 15, _(PULS_STR_FIELD_SPIN_UP_TIME), &self->spin_up_label);

    self->surface_frame = create_section_frame (_(PULS_STR_SECTION_SURFACE_SCAN));
    gtk_box_append (GTK_BOX (self->content_box), self->surface_frame);

    GtkWidget *ss_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start   (ss_box, 16);
    gtk_widget_set_margin_end     (ss_box, 16);
    gtk_widget_set_margin_top     (ss_box, 12);
    gtk_widget_set_margin_bottom  (ss_box, 12);
    gtk_frame_set_child (GTK_FRAME (self->surface_frame), ss_box);

    GtkWidget *ss_ctrl = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append (GTK_BOX (ss_box), ss_ctrl);

    self->surface_start_btn = gtk_button_new_with_label (_(PULS_STR_BTN_START_SURFACE));
    gtk_widget_add_css_class (self->surface_start_btn, "suggested-action");
    g_signal_connect (self->surface_start_btn, "clicked",
                      G_CALLBACK (on_surface_start_clicked), self);
    gtk_box_append (GTK_BOX (ss_ctrl), self->surface_start_btn);

    self->surface_stop_btn = gtk_button_new_with_label (_(PULS_STR_BTN_STOP_SURFACE));
    gtk_widget_add_css_class (self->surface_stop_btn, "destructive-action");
    gtk_widget_set_sensitive (self->surface_stop_btn, FALSE);
    g_signal_connect (self->surface_stop_btn, "clicked",
                      G_CALLBACK (on_surface_stop_clicked), self);
    gtk_box_append (GTK_BOX (ss_ctrl), self->surface_stop_btn);

    self->surface_status_label = gtk_label_new (_(PULS_STR_SURFACE_HINT));
    gtk_widget_add_css_class (self->surface_status_label, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (self->surface_status_label), 0.0);
    gtk_label_set_wrap   (GTK_LABEL (self->surface_status_label), TRUE);
    gtk_box_append (GTK_BOX (ss_box), self->surface_status_label);

    self->surface_progress_bar = gtk_progress_bar_new ();
    gtk_widget_set_visible (self->surface_progress_bar, FALSE);
    gtk_box_append (GTK_BOX (ss_box), self->surface_progress_bar);

    GtkWidget *ss_results = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 24);
    gtk_box_append (GTK_BOX (ss_box), ss_results);

    self->surface_ok_label = gtk_label_new (_(PULS_STR_SURFACE_OK));
    gtk_widget_add_css_class (self->surface_ok_label, "status-ok");
    gtk_box_append (GTK_BOX (ss_results), self->surface_ok_label);

    self->surface_slow_label = gtk_label_new (_(PULS_STR_SURFACE_SLOW));
    gtk_widget_add_css_class (self->surface_slow_label, "status-warn");
    gtk_box_append (GTK_BOX (ss_results), self->surface_slow_label);

    self->surface_error_label = gtk_label_new (_(PULS_STR_SURFACE_ERRORS));
    gtk_widget_add_css_class (self->surface_error_label, "status-fail");
    gtk_box_append (GTK_BOX (ss_results), self->surface_error_label);

    /* Seek Latency frame (Group I) — appended after surface scan */
    self->seek_frame = create_section_frame (_(PULS_STR_SECTION_SEEK_LATENCY));
    gtk_box_append (GTK_BOX (self->content_box), self->seek_frame);

    GtkWidget *sk_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start   (sk_box, 16);
    gtk_widget_set_margin_end     (sk_box, 16);
    gtk_widget_set_margin_top     (sk_box, 12);
    gtk_widget_set_margin_bottom  (sk_box, 12);
    gtk_frame_set_child (GTK_FRAME (self->seek_frame), sk_box);

    GtkWidget *sk_ctrl = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append (GTK_BOX (sk_box), sk_ctrl);

    self->seek_start_btn = gtk_button_new_with_label (_(PULS_STR_BTN_SEEK_LATENCY));
    g_signal_connect (self->seek_start_btn, "clicked",
                      G_CALLBACK (on_seek_start_clicked), self);
    gtk_box_append (GTK_BOX (sk_ctrl), self->seek_start_btn);

    self->seek_status_label = gtk_label_new (_(PULS_STR_SEEK_HINT));
    gtk_widget_add_css_class (self->seek_status_label, "dim-label");
    gtk_label_set_xalign (GTK_LABEL (self->seek_status_label), 0.0);
    gtk_box_append (GTK_BOX (sk_box), self->seek_status_label);

    GtkWidget *sk_results = gtk_grid_new ();
    gtk_grid_set_column_spacing (GTK_GRID (sk_results), 24);
    gtk_grid_set_row_spacing    (GTK_GRID (sk_results), 4);
    gtk_box_append (GTK_BOX (sk_box), sk_results);

    GtkWidget *sk_avg_key = gtk_label_new (_(PULS_STR_SEEK_AVERAGE));
    gtk_widget_add_css_class (sk_avg_key, "info-key");
    gtk_label_set_xalign (GTK_LABEL (sk_avg_key), 0.0);
    gtk_grid_attach (GTK_GRID (sk_results), sk_avg_key, 0, 0, 1, 1);
    self->seek_avg_label = gtk_label_new ("—");
    gtk_widget_add_css_class (self->seek_avg_label, "info-value");
    gtk_grid_attach (GTK_GRID (sk_results), self->seek_avg_label, 1, 0, 1, 1);

    GtkWidget *sk_min_key = gtk_label_new (_(PULS_STR_SEEK_MIN));
    gtk_widget_add_css_class (sk_min_key, "info-key");
    gtk_label_set_xalign (GTK_LABEL (sk_min_key), 0.0);
    gtk_grid_attach (GTK_GRID (sk_results), sk_min_key, 2, 0, 1, 1);
    self->seek_min_label = gtk_label_new ("—");
    gtk_widget_add_css_class (self->seek_min_label, "info-value");
    gtk_grid_attach (GTK_GRID (sk_results), self->seek_min_label, 3, 0, 1, 1);

    GtkWidget *sk_max_key = gtk_label_new (_(PULS_STR_SEEK_MAX));
    gtk_widget_add_css_class (sk_max_key, "info-key");
    gtk_label_set_xalign (GTK_LABEL (sk_max_key), 0.0);
    gtk_grid_attach (GTK_GRID (sk_results), sk_max_key, 4, 0, 1, 1);
    self->seek_max_label = gtk_label_new ("—");
    gtk_widget_add_css_class (self->seek_max_label, "info-value");
    gtk_grid_attach (GTK_GRID (sk_results), self->seek_max_label, 5, 0, 1, 1);
}


GtkWidget *
puls_disk_info_view_new (void)
{
    return g_object_new (PULS_TYPE_DISK_INFO_VIEW, NULL);
}

static gchar *
get_wear_level_string (PulsSmartData *data)
{
    if (data == NULL)
        return g_strdup ("N/A");

    PulsNvmeHealth *nvme = puls_smart_data_get_nvme_health (data);
    if (nvme) {
        int remaining = 100 - (int)nvme->percentage_used;
        if (remaining < 0) remaining = 0;
        if (remaining > 100) remaining = 100;
        return g_strdup_printf ("%d%% Remaining Life (%d%% Used)", remaining, (int)nvme->percentage_used);
    }

    GArray *attrs = puls_smart_data_get_ata_attributes (data);
    if (attrs && attrs->len > 0) {
        for (guint i = 0; i < attrs->len; i++) {
            PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
            if (attr->id == 231) {
                int remaining = attr->current;
                int used = 100 - remaining;
                if (used < 0) used = 0;
                return g_strdup_printf ("%d%% Remaining Life (%d%% Used)", remaining, used);
            }
            if (attr->id == 202) {
                int remaining = attr->current;
                int used = 100 - remaining;
                if (used < 0) used = 0;
                return g_strdup_printf ("%d%% Remaining Life (%d%% Used)", remaining, used);
            }
            if (attr->id == 233) {
                int remaining = attr->current;
                int used = 100 - remaining;
                if (used < 0) used = 0;
                return g_strdup_printf ("%d%% Remaining Life (%d%% Used)", remaining, used);
            }
        }
    }

    PulsDriveType dtype = puls_smart_data_get_drive_type (data);
    if (puls_drive_type_is_ssd (dtype)) {
        return g_strdup (_(PULS_STR_NA_SSD));
    } else {
        return g_strdup (_(PULS_STR_NA_HDD));
    }
}

static gchar *
get_unsafe_shutdowns_string (PulsSmartData *data)
{
    if (data == NULL)
        return g_strdup ("N/A");

    PulsNvmeHealth *nvme = puls_smart_data_get_nvme_health (data);
    if (nvme) {
        return puls_format_number (nvme->unsafe_shutdowns);
    }

    GArray *attrs = puls_smart_data_get_ata_attributes (data);
    if (attrs && attrs->len > 0) {
        for (guint i = 0; i < attrs->len; i++) {
            PulsSmartAttribute *attr = &g_array_index (attrs, PulsSmartAttribute, i);
            if (attr->id == 174 || attr->id == 192) {
                return puls_format_number (attr->raw_value);
            }
        }
    }

    return g_strdup ("N/A");
}

static gchar *
get_mount_points_string (const gchar *device_path)
{
    if (device_path == NULL)
        return g_strdup (_(PULS_STR_NOT_MOUNTED));

    GList *parts = puls_get_disk_partitions (device_path);
    if (parts == NULL) {
        return g_strdup (_(PULS_STR_NOT_MOUNTED));
    }

    g_autoptr(GString) gstr = g_string_new (NULL);
    for (GList *l = parts; l != NULL; l = l->next) {
        PulsPartitionInfo *pinfo = l->data;
        if (pinfo->mount_point) {
            if (gstr->len > 0) {
                g_string_append (gstr, ", ");
            }
            g_string_append (gstr, pinfo->mount_point);
        }
    }
    g_list_free_full (parts, (GDestroyNotify)puls_partition_info_free);

    if (gstr->len > 0) {
        return g_string_free (g_steal_pointer (&gstr), FALSE);
    } else {
        return g_strdup (_(PULS_STR_NOT_MOUNTED));
    }
}

static gboolean
is_system_mount (const gchar *mp)
{
    if (mp == NULL) return TRUE;
    if (g_strcmp0 (mp, "/boot") == 0 ||
        g_str_has_prefix (mp, "/boot/") ||
        g_strcmp0 (mp, "/etc") == 0 ||
        g_str_has_prefix (mp, "/etc/") ||
        g_strcmp0 (mp, "/sys") == 0 ||
        g_str_has_prefix (mp, "/sys/") ||
        g_strcmp0 (mp, "/proc") == 0 ||
        g_str_has_prefix (mp, "/proc/") ||
        g_strcmp0 (mp, "/dev") == 0 ||
        g_str_has_prefix (mp, "/dev/") ||
        g_strcmp0 (mp, "/run") == 0 ||
        g_str_has_prefix (mp, "/run/"))
        return TRUE;
    return FALSE;
}

static gchar *
get_device_benchmark_dir (const gchar *device_path)
{
    if (device_path == NULL)
        return NULL;

    GList *parts = puls_get_disk_partitions (device_path);
    gchar *writeable_dir = NULL;
    const gchar *home_dir = g_get_home_dir ();

    for (GList *l = parts; l != NULL; l = l->next) {
        PulsPartitionInfo *pinfo = l->data;
        if (pinfo->mount_point && !is_system_mount (pinfo->mount_point) && g_access (pinfo->mount_point, W_OK) == 0) {
            writeable_dir = g_strdup (pinfo->mount_point);
            break;
        }
    }

    if (writeable_dir == NULL && home_dir != NULL) {
        PulsPartitionInfo *best_match = NULL;
        size_t best_len = 0;

        for (GList *l = parts; l != NULL; l = l->next) {
            PulsPartitionInfo *pinfo = l->data;
            if (pinfo->mount_point) {
                size_t len = strlen (pinfo->mount_point);
                if (g_str_has_prefix (home_dir, pinfo->mount_point)) {
                    if (len > best_len) {
                        best_len = len;
                        best_match = pinfo;
                    }
                }
            }
        }

        if (best_match != NULL) {
            writeable_dir = g_strdup (home_dir);
        }
    }

    g_list_free_full (parts, (GDestroyNotify)puls_partition_info_free);
    return writeable_dir;
}

static gchar *
get_sysfs_io_scheduler (const gchar *base)
{
    g_autofree gchar *path = g_build_filename ("/sys/block", base, "queue/scheduler", NULL);
    g_autofree gchar *contents = NULL;
    if (g_file_get_contents (path, &contents, NULL, NULL)) {
        g_strstrip (contents);
        gchar *start = strchr (contents, '[');
        gchar *end = strchr (contents, ']');
        if (start && end && end > start) {
            return g_strndup (start + 1, end - start - 1);
        }
        return g_strdup (contents);
    }
    return g_strdup ("N/A");
}

static gchar *
get_sysfs_read_ahead (const gchar *base)
{
    g_autofree gchar *path = g_build_filename ("/sys/block", base, "queue/read_ahead_kb", NULL);
    g_autofree gchar *contents = NULL;
    if (g_file_get_contents (path, &contents, NULL, NULL)) {
        g_strstrip (contents);
        return g_strdup_printf ("%s KB", contents);
    }
    return g_strdup ("N/A");
}

static gchar *
get_sysfs_write_cache (const gchar *base)
{
    g_autofree gchar *path = g_build_filename ("/sys/block", base, "queue/write_cache", NULL);
    g_autofree gchar *contents = NULL;
    if (g_file_get_contents (path, &contents, NULL, NULL)) {
        g_strstrip (contents);
        PulsLang lang = puls_i18n_get_lang ();
        if (g_ascii_strcasecmp (contents, "write back") == 0) {
            return g_strdup (lang == PULS_LANG_TR ? "Geri Yazma (Etkin)" : "Write Back (Enabled)");
        } else if (g_ascii_strcasecmp (contents, "write through") == 0) {
            return g_strdup (lang == PULS_LANG_TR ? "Doğrudan Yazma" : "Write Through");
        }
        return g_strdup (contents);
    }
    return g_strdup ("N/A");
}

static gchar *
get_sysfs_trim_support (const gchar *base)
{
    g_autofree gchar *path = g_build_filename ("/sys/block", base, "queue/discard_max_bytes", NULL);
    g_autofree gchar *contents = NULL;
    if (g_file_get_contents (path, &contents, NULL, NULL)) {
        g_strstrip (contents);
        guint64 max_bytes = g_ascii_strtoull (contents, NULL, 10);
        if (max_bytes > 0) {
            return g_strdup ("Supported");
        } else {
            return g_strdup ("Not Supported");
        }
    }
    return g_strdup ("N/A");
}

void
puls_disk_info_view_set_data (PulsDiskInfoView *self,
                              PulsSmartData    *data)
{
    g_return_if_fail (PULS_IS_DISK_INFO_VIEW (self));

    if (data == NULL)
        return;

    g_free (self->current_device);
    self->current_device = g_strdup (puls_smart_data_get_device_path (data));

    if (self->live_timer_id != 0) {
        g_source_remove (self->live_timer_id);
        self->live_timer_id = 0;
    }

    puls_io_graph_clear (PULS_IO_GRAPH (self->io_graph));
    self->has_last_stats = FALSE;

    self->live_timer_id = g_timeout_add (1000, live_timer_func, self);

    const gchar *model = puls_smart_data_get_model_name (data);
    gtk_label_set_text (GTK_LABEL (self->model_label),
                        model ? model : "Unknown");

    const gchar *serial = puls_smart_data_get_serial_number (data);
    gtk_label_set_text (GTK_LABEL (self->serial_label),
                        serial ? serial : "N/A");

    const gchar *fw = puls_smart_data_get_firmware_version (data);
    gtk_label_set_text (GTK_LABEL (self->firmware_label),
                        fw ? fw : "N/A");

    const gchar *iface = puls_smart_data_get_interface_type (data);
    gtk_label_set_text (GTK_LABEL (self->interface_label),
                        iface ? iface : "N/A");

    const gchar *std = puls_smart_data_get_standard (data);
    gtk_label_set_text (GTK_LABEL (self->standard_label),
                        std ? std : "N/A");

    const gchar *tm = puls_smart_data_get_transfer_mode (data);
    gtk_label_set_text (GTK_LABEL (self->transfer_mode_label),
                        tm ? tm : "N/A");

    guint32 lbs = puls_smart_data_get_logical_sector_size (data);
    guint32 pbs = puls_smart_data_get_physical_sector_size (data);
    if (lbs > 0 && pbs > 0) {
        g_autofree gchar *sector_str = g_strdup_printf ("%u B / %u B", lbs, pbs);
        gtk_label_set_text (GTK_LABEL (self->sector_size_label), sector_str);
    } else if (lbs > 0) {
        g_autofree gchar *sector_str = g_strdup_printf ("%u B", lbs);
        gtk_label_set_text (GTK_LABEL (self->sector_size_label), sector_str);
    } else {
        gtk_label_set_text (GTK_LABEL (self->sector_size_label), "N/A");
    }

    const gchar *ff = puls_smart_data_get_form_factor (data);
    PulsFormFactor ff_enum = puls_smart_data_get_form_factor_enum (data);
    if (ff_enum == PULS_FORM_FACTOR_UNKNOWN)
        ff_enum = puls_detect_form_factor_for_smart_data (data);

    const gchar *ff_display = (ff_enum != PULS_FORM_FACTOR_UNKNOWN)
                              ? puls_form_factor_to_string (ff_enum)
                              : (ff ? ff : "N/A");
    gtk_label_set_text (GTK_LABEL (self->form_factor_label), ff_display);
    gtk_widget_set_halign (self->form_factor_label, GTK_ALIGN_START);
    if (ff_enum != PULS_FORM_FACTOR_UNKNOWN)
        gtk_widget_add_css_class (self->form_factor_label, "form-factor-badge");
    else
        gtk_widget_remove_css_class (self->form_factor_label, "form-factor-badge");

    const gchar *dev_path = puls_smart_data_get_device_path (data);
    const gchar *ctrl_path = puls_smart_data_get_controller_path (data);
    const gchar *sg_path = puls_smart_data_get_scsi_generic_path (data);
    const gchar *raid_status = puls_smart_data_get_raid_member_status (data);
    const gchar *zfs_status = puls_smart_data_get_zfs_member_status (data);
    guint32 nsid = puls_smart_data_get_nvme_nsid (data);
    g_autoptr(GString) display = g_string_new (NULL);
    if (dev_path && ctrl_path && nsid > 0) {
        g_string_append_printf (display, "%s (Controller: %s, NSID %u)",
                                dev_path, ctrl_path, nsid);
    } else if (dev_path && ctrl_path) {
        g_string_append_printf (display, "%s (Controller: %s)",
                                dev_path, ctrl_path);
    } else if (dev_path && sg_path) {
        g_string_append_printf (display, "%s (SG: %s)",
                                dev_path, sg_path);
    } else {
        g_string_append (display, dev_path ? dev_path : "N/A");
    }

    if (raid_status != NULL && raid_status[0] != '\0')
        g_string_append_printf (display, " — %s", raid_status);
    if (zfs_status != NULL && zfs_status[0] != '\0')
        g_string_append_printf (display, " — %s", zfs_status);

    gtk_label_set_text (GTK_LABEL (self->device_path_label), display->str);
    gtk_widget_set_tooltip_text (self->device_path_label, display->str);

    gint r_rpm = puls_smart_data_get_rotation_rpm (data);
    if (r_rpm == 0) {
        gtk_label_set_text (GTK_LABEL (self->rotation_rate_label), "Solid State Device (SSD)");
        set_row_visible (self->rotation_rate_label, FALSE);
    } else if (r_rpm > 0) {
        g_autofree gchar *rpm_str = g_strdup_printf ("%d RPM", r_rpm);
        gtk_label_set_text (GTK_LABEL (self->rotation_rate_label), rpm_str);
        set_row_visible (self->rotation_rate_label, TRUE);
    } else {
        gtk_label_set_text (GTK_LABEL (self->rotation_rate_label), "N/A");
        set_row_visible (self->rotation_rate_label, FALSE);
    }

    g_autofree gchar *wear_str = get_wear_level_string (data);
    gtk_label_set_text (GTK_LABEL (self->wear_level_label), wear_str);

    g_autofree gchar *unsafe_str = get_unsafe_shutdowns_string (data);
    gtk_label_set_text (GTK_LABEL (self->unsafe_shutdowns_label), unsafe_str);

    g_autofree gchar *mount_str = get_mount_points_string (self->current_device);
    gtk_label_set_text (GTK_LABEL (self->mount_points_label), mount_str);
    gtk_widget_set_tooltip_text (self->mount_points_label, mount_str);

    const gchar *dev_base = strrchr (self->current_device, '/');
    dev_base = dev_base ? dev_base + 1 : self->current_device;

    g_autofree gchar *sched_str = get_sysfs_io_scheduler (dev_base);
    gtk_label_set_text (GTK_LABEL (self->io_scheduler_label), sched_str);

    g_autofree gchar *read_ahead_str = get_sysfs_read_ahead (dev_base);
    gtk_label_set_text (GTK_LABEL (self->read_ahead_label), read_ahead_str);

    g_autofree gchar *write_cache_str = get_sysfs_write_cache (dev_base);
    gtk_label_set_text (GTK_LABEL (self->write_cache_label), write_cache_str);

    g_autofree gchar *trim_support_str = get_sysfs_trim_support (dev_base);
    gtk_label_set_text (GTK_LABEL (self->trim_support_label), trim_support_str);

    guint64 cap = puls_smart_data_get_capacity_bytes (data);
    if (cap > 0) {
        PulsSettings *settings = puls_settings_get_default ();
        PulsCapacityUnit cap_unit = puls_settings_get_capacity_unit (settings);
        g_autofree gchar *cap_str = puls_format_capacity_unit (cap, cap_unit);
        g_autofree gchar *exact_str = puls_format_number (cap);
        g_autofree gchar *tip = g_strdup_printf ("%" G_GUINT64_FORMAT " bytes (%s bytes)", cap, exact_str);
        gtk_label_set_text (GTK_LABEL (self->capacity_label), cap_str);
        gtk_widget_set_tooltip_text (self->capacity_label, tip);
    } else {
        gtk_label_set_text (GTK_LABEL (self->capacity_label), "N/A");
        gtk_widget_set_tooltip_text (self->capacity_label, NULL);
    }

    gint rpm = puls_smart_data_get_rotation_rpm (data);
    PulsDriveType dtype = puls_smart_data_get_drive_type (data);
    g_autofree gchar *type_str = NULL;
    if (rpm == 0)
        type_str = g_strdup_printf ("%s (SSD)", puls_drive_type_to_string (dtype));
    else if (rpm > 0)
        type_str = g_strdup_printf ("%s (%d RPM)", puls_drive_type_to_string (dtype), rpm);
    else
        type_str = g_strdup (puls_drive_type_to_string (dtype));
    gtk_label_set_text (GTK_LABEL (self->rotation_label), type_str);

    gboolean has_smart = puls_smart_data_get_smart_enabled (data);
    gboolean trim = puls_smart_data_get_supports_trim (data);
    gboolean ncq  = puls_smart_data_get_supports_ncq (data);
    gint ncq_qd   = puls_smart_data_get_ncq_queue_depth (data);
    gboolean apm  = puls_smart_data_get_supports_apm (data);
    gboolean aam  = puls_smart_data_get_supports_aam (data);
    gboolean ds   = puls_smart_data_get_supports_devsleep (data);
    gboolean wc   = puls_smart_data_get_supports_write_cache (data);
    gboolean sec_locked = puls_smart_data_get_ata_security_locked (data);
    gboolean sec_frozen = puls_smart_data_get_ata_security_frozen (data);

    g_autoptr(GString) feats = g_string_new (NULL);
    if (has_smart) g_string_append (feats, "SMART ");
    if (aam) g_string_append (feats, "AAM ");
    if (apm) g_string_append (feats, "APM ");
    if (ncq) {
        if (ncq_qd > 0)
            g_string_append_printf (feats, "NCQ(QD%d) ", ncq_qd);
        else
            g_string_append (feats, "NCQ ");
    }
    if (trim) g_string_append (feats, "TRIM ");
    if (ds) g_string_append (feats, "DevSleep ");
    if (wc) g_string_append (feats, "WriteCache ");
    if (sec_locked) g_string_append (feats, "SecLocked ");
    else if (sec_frozen) g_string_append (feats, "SecFrozen ");

    if (feats->len > 0)
        g_string_truncate (feats, feats->len - 1);
    else
        g_string_assign (feats, "None");

    gtk_label_set_text (GTK_LABEL (self->features_label), feats->str);

    PulsHealthStatus health = puls_smart_data_get_health (data);
    gint temp = puls_smart_data_get_temperature (data);

    PulsSettings *settings = puls_settings_get_default ();
    gint caution_limit = puls_settings_get_caution_temp (settings);
    if (temp >= caution_limit && health == PULS_HEALTH_GOOD) {
        health = PULS_HEALTH_CAUTION;
    }

    puls_health_indicator_set_status (
        PULS_HEALTH_INDICATOR (self->health_indicator), health);

    gint health_pct = puls_smart_data_get_health_percent (data);
    puls_health_indicator_set_health_percent (
        PULS_HEALTH_INDICATOR (self->health_indicator), health_pct);

    gint lifetime_days = puls_smart_data_get_estimated_lifetime_days (data);
    puls_health_indicator_set_lifetime_days (
        PULS_HEALTH_INDICATOR (self->health_indicator), lifetime_days);

    if (temp >= 0) {
        puls_temp_history_add_sample (self->temp_history, temp);
        gint min_t = puls_temp_history_get_min (self->temp_history);
        gint max_t = puls_temp_history_get_max (self->temp_history);
        gint avg_t = puls_temp_history_get_avg (self->temp_history);
        gboolean use_f = puls_settings_get_use_fahrenheit (settings);

        if (use_f) {
            gint min_f = (min_t * 9 / 5) + 32;
            gint max_f = (max_t * 9 / 5) + 32;
            gint avg_f = (avg_t * 9 / 5) + 32;
            g_autofree gchar *stats_str = g_strdup_printf ("Min: %d °F  |  Max: %d °F  |  Avg: %d °F", min_f, max_f, avg_f);
            gtk_label_set_text (GTK_LABEL (self->temp_stats_label), stats_str);
        } else {
            g_autofree gchar *stats_str = g_strdup_printf ("Min: %d °C  |  Max: %d °C  |  Avg: %d °C", min_t, max_t, avg_t);
            gtk_label_set_text (GTK_LABEL (self->temp_stats_label), stats_str);
        }
    } else {
        gtk_label_set_text (GTK_LABEL (self->temp_stats_label), "Min: —  |  Max: —  |  Avg: —");
    }

    puls_smart_history_record (puls_smart_history_get_default (), data);

    puls_temperature_widget_set_temperature (
        PULS_TEMPERATURE_WIDGET (self->temperature_widget), temp);

    guint64 hours = puls_smart_data_get_power_on_hours (data);
    if (hours > 0) {
        g_autofree gchar *hours_str = puls_format_hours (hours);
        g_autofree gchar *num_str = puls_format_number (hours);
        g_autofree gchar *final = g_strdup_printf ("%s (%s h)", hours_str, num_str);
        gtk_label_set_text (GTK_LABEL (self->power_hours_label), final);
    } else {
        gtk_label_set_text (GTK_LABEL (self->power_hours_label), "N/A");
    }

    guint64 cycles = puls_smart_data_get_power_cycle_count (data);
    if (cycles > 0) {
        g_autofree gchar *cycles_str = puls_format_number (cycles);
        gtk_label_set_text (GTK_LABEL (self->power_cycles_label), cycles_str);
    } else {
        gtk_label_set_text (GTK_LABEL (self->power_cycles_label), "N/A");
    }

    guint64 written = puls_smart_data_get_total_bytes_written (data);
    if (written > 0) {
        g_autofree gchar *w_str = puls_format_bytes (written);
        gtk_label_set_text (GTK_LABEL (self->total_written_label), w_str);
        set_row_visible (self->total_written_label, TRUE);
    } else {
        gtk_label_set_text (GTK_LABEL (self->total_written_label), "N/A");
        set_row_visible (self->total_written_label, FALSE);
    }

    guint64 read_bytes = puls_smart_data_get_total_bytes_read (data);
    if (read_bytes > 0) {
        g_autofree gchar *r_str = puls_format_bytes (read_bytes);
        gtk_label_set_text (GTK_LABEL (self->total_read_label), r_str);
        set_row_visible (self->total_read_label, TRUE);
    } else {
        gtk_label_set_text (GTK_LABEL (self->total_read_label), "N/A");
        set_row_visible (self->total_read_label, FALSE);
    }

    GtkWidget *child;
    while ((child = gtk_widget_get_first_child (self->partitions_box)) != NULL) {
        gtk_box_remove (GTK_BOX (self->partitions_box), child);
    }

    GList *parts = puls_get_disk_partitions (self->current_device);

    gtk_combo_box_text_remove_all (GTK_COMBO_BOX_TEXT (self->fix_disk_combo));
    if (parts == NULL) {
        GtkWidget *no_parts = gtk_label_new (_(PULS_STR_PARTITIONS_EMPTY));
        gtk_widget_add_css_class (no_parts, "dim-label");
        gtk_label_set_xalign (GTK_LABEL (no_parts), 0.0);
        gtk_box_append (GTK_BOX (self->partitions_box), no_parts);
    } else {
        for (GList *l = parts; l != NULL; l = l->next) {
            PulsPartitionInfo *pinfo = l->data;
            GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);

            GtkWidget *dev_lbl = gtk_label_new (pinfo->device_path);
            gtk_widget_add_css_class (dev_lbl, "bold");
            gtk_box_append (GTK_BOX (row), dev_lbl);

            g_autofree gchar *mp_str = g_strdup_printf ("%s (%s)", pinfo->mount_point, pinfo->fs_type);
            GtkWidget *mp_lbl = gtk_label_new (mp_str);
            gtk_widget_add_css_class (mp_lbl, "dim-label");
            gtk_widget_set_hexpand (mp_lbl, TRUE);
            gtk_label_set_xalign (GTK_LABEL (mp_lbl), 0.0);
            gtk_box_append (GTK_BOX (row), mp_lbl);

            if (pinfo->total_bytes > 0) {
                guint64 used = pinfo->total_bytes - pinfo->available_bytes;
                gdouble pct = (gdouble)used / pinfo->total_bytes;

                g_autofree gchar *used_str = puls_format_bytes (used);
                g_autofree gchar *total_str = puls_format_bytes (pinfo->total_bytes);
                g_autofree gchar *usage_str = g_strdup_printf ("%s / %s (%.1f%%)", used_str, total_str, pct * 100.0);

                GtkWidget *use_lbl = gtk_label_new (usage_str);
                gtk_box_append (GTK_BOX (row), use_lbl);

                GtkWidget *pb = gtk_progress_bar_new ();
                gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (pb), pct);
                gtk_widget_set_size_request (pb, 80, -1);
                gtk_widget_set_valign (pb, GTK_ALIGN_CENTER);
                gtk_box_append (GTK_BOX (row), pb);
            } else {
                GtkWidget *use_lbl = gtk_label_new (_(PULS_STR_PARTITION_UNKNOWN_SIZE));
                gtk_box_append (GTK_BOX (row), use_lbl);
            }

            gtk_box_append (GTK_BOX (self->partitions_box), row);
        }
        g_list_free_full (parts, (GDestroyNotify)puls_partition_info_free);
    }

    GList *all_parts = puls_get_all_disk_partitions (self->current_device);
    if (all_parts) {
        for (GList *l = all_parts; l != NULL; l = l->next) {
            PulsPartitionInfo *pinfo = l->data;
            gtk_combo_box_text_append_text (GTK_COMBO_BOX_TEXT (self->fix_disk_combo), pinfo->device_path);
        }
        gtk_combo_box_set_active (GTK_COMBO_BOX (self->fix_disk_combo), 0);
        gtk_widget_set_sensitive (self->fix_disk_btn, TRUE);
        g_list_free_full (all_parts, (GDestroyNotify)puls_partition_info_free);
    } else {
        gtk_widget_set_sensitive (self->fix_disk_btn, FALSE);
    }

    gboolean testing = puls_smart_data_get_self_test_in_progress (data);
    if (testing) {
        gint test_pct = puls_smart_data_get_self_test_percent (data);
        PulsLang lang = puls_i18n_get_lang ();

        g_autofree gchar *stat_msg = g_strdup_printf (
            lang == PULS_LANG_TR ? "Test çalışıyor... (%%%d tamamlandı)" : "Self-test in progress... (%d%% completed)",
            test_pct);
        gtk_label_set_text (GTK_LABEL (self->test_status_label), stat_msg);

        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (self->test_progress_bar), (gdouble)test_pct / 100.0);
        gtk_widget_set_visible (self->test_progress_bar, TRUE);

        gtk_widget_set_sensitive (self->short_test_btn, FALSE);
        gtk_widget_set_sensitive (self->long_test_btn, FALSE);
        gtk_widget_set_sensitive (self->abort_test_btn, TRUE);
    } else {
        gtk_label_set_text (GTK_LABEL (self->test_status_label), _(PULS_STR_TEST_NO_RUNNING));
        gtk_widget_set_visible (self->test_progress_bar, FALSE);

        gtk_widget_set_sensitive (self->short_test_btn, TRUE);
        gtk_widget_set_sensitive (self->long_test_btn, TRUE);
        gtk_widget_set_sensitive (self->abort_test_btn, FALSE);
    }

    GArray *attrs = puls_smart_data_get_ata_attributes (data);
    if (attrs == NULL || attrs->len == 0) {
        gtk_widget_set_visible (self->smart_frame, FALSE);
    } else {
        gtk_widget_set_visible (self->smart_frame, TRUE);
        puls_smart_table_set_data (PULS_SMART_TABLE (self->smart_table), data);
    }

    PulsNvmeHealth *nvme = puls_smart_data_get_nvme_health (data);
    if (nvme) {
        gtk_widget_set_visible (self->nvme_frame, TRUE);

        g_autofree gchar *cw = g_strdup_printf ("0x%02X%s", nvme->critical_warning,
            nvme->critical_warning == 0 ? " (None)" : " (WARNING)");
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[0]), cw);

        g_autofree gchar *as = g_strdup_printf ("%d%%", nvme->available_spare);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[1]), as);

        g_autofree gchar *ast = g_strdup_printf ("%d%%", nvme->available_spare_threshold);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[2]), ast);

        g_autofree gchar *pu = g_strdup_printf ("%d%%", nvme->percentage_used);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[3]), pu);

        g_autofree gchar *dur = puls_format_number (nvme->data_units_read);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[4]), dur);

        g_autofree gchar *duw = puls_format_number (nvme->data_units_written);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[5]), duw);

        g_autofree gchar *hrc = puls_format_number (nvme->host_read_commands);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[6]), hrc);

        g_autofree gchar *hwc = puls_format_number (nvme->host_write_commands);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[7]), hwc);

        g_autofree gchar *cbt_num = puls_format_number (nvme->controller_busy_time);
        g_autofree gchar *cbt_full = g_strdup_printf ("%s min", cbt_num);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[8]), cbt_full);

        g_autofree gchar *pc = puls_format_number (nvme->power_cycles);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[9]), pc);

        g_autofree gchar *poh_str = puls_format_hours (nvme->power_on_hours);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[10]), poh_str);

        g_autofree gchar *us = puls_format_number (nvme->unsafe_shutdowns);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[11]), us);

        g_autofree gchar *me = puls_format_number (nvme->media_errors);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[12]), me);

        g_autofree gchar *ele = puls_format_number (nvme->error_log_entries);
        gtk_label_set_text (GTK_LABEL (self->nvme_labels[13]), ele);
    } else {
        gtk_widget_set_visible (self->nvme_frame, FALSE);
    }

    if (self->bench_running && self->bench_cancellable) {
        g_cancellable_cancel (self->bench_cancellable);
    }

    /* Group J: Extended drive details */
    {
        guint32 bufsz = puls_smart_data_get_buffer_size_kb (data);
        if (bufsz > 0) {
            g_autofree gchar *s = g_strdup_printf ("%u KB", bufsz);
            gtk_label_set_text (GTK_LABEL (self->buffer_size_label), s);
            set_row_visible (self->buffer_size_label, TRUE);
        } else {
            gtk_label_set_text (GTK_LABEL (self->buffer_size_label), "N/A");
            set_row_visible (self->buffer_size_label, FALSE);
        }

        gint apm = puls_smart_data_get_apm_level (data);
        if (apm >= 0) {
            g_autofree gchar *s = g_strdup_printf ("%d", apm);
            gtk_label_set_text (GTK_LABEL (self->apm_label), s);
            set_row_visible (self->apm_label, TRUE);
        } else {
            gtk_label_set_text (GTK_LABEL (self->apm_label), "N/A");
            set_row_visible (self->apm_label, FALSE);
        }

        gint aam = puls_smart_data_get_aam_level (data);
        if (aam >= 0) {
            g_autofree gchar *s = g_strdup_printf ("%d", aam);
            gtk_label_set_text (GTK_LABEL (self->aam_label), s);
            set_row_visible (self->aam_label, TRUE);
        } else {
            gtk_label_set_text (GTK_LABEL (self->aam_label), "N/A");
            set_row_visible (self->aam_label, FALSE);
        }

        gint spin = puls_smart_data_get_spin_up_time_ms (data);
        if (spin >= 0) {
            g_autofree gchar *s = g_strdup_printf ("%d ms", spin);
            gtk_label_set_text (GTK_LABEL (self->spin_up_label), s);
            set_row_visible (self->spin_up_label, TRUE);
        } else {
            gtk_label_set_text (GTK_LABEL (self->spin_up_label), "N/A");
            set_row_visible (self->spin_up_label, FALSE);
        }

        guint64 errs = puls_smart_data_get_error_count_total (data);
        if (errs > 0) {
            g_autofree gchar *s = puls_format_number (errs);
            gtk_label_set_text (GTK_LABEL (self->error_count_label), s);
        } else {
            gtk_label_set_text (GTK_LABEL (self->error_count_label), "0");
        }
        set_row_visible (self->error_count_label, TRUE);
    }


    for (gint i = 0; i < 4; i++) {
        gtk_label_set_text (GTK_LABEL (self->bench_read_labels[i]), "—");
        gtk_label_set_text (GTK_LABEL (self->bench_write_labels[i]), "—");
    }

    gchar *bench_dir = get_device_benchmark_dir (self->current_device);
    if (bench_dir != NULL) {
        gtk_widget_set_sensitive (self->bench_start_btn, TRUE);
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), "Ready to benchmark.");
        g_free (bench_dir);
    } else {
        gtk_widget_set_sensitive (self->bench_start_btn, FALSE);
        gtk_label_set_text (GTK_LABEL (self->bench_status_label), "Benchmark disabled: No writeable partition mounted on this drive.");
    }
    gtk_widget_set_sensitive (self->bench_runs_combo, TRUE);
    gtk_widget_set_sensitive (self->bench_size_combo, TRUE);
}

static void
update_frame_title (GtkFrame *frame, const gchar *title)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *lbl = gtk_label_new (title);
    gtk_widget_add_css_class (lbl, "section-title");
    gtk_widget_set_margin_start (lbl, 16);
    gtk_widget_set_margin_top (lbl, 12);
    gtk_label_set_xalign (GTK_LABEL (lbl), 0.0);
    gtk_box_append (GTK_BOX (box), lbl);
    gtk_frame_set_label_widget (frame, box);
}

static void
update_key_label (GtkWidget *val_label, PulsStringId id)
{
    if (!val_label)
        return;
    GtkWidget *key = g_object_get_data (G_OBJECT (val_label), "key-label");
    if (key)
        gtk_label_set_text (GTK_LABEL (key), _(id));
}

void
puls_disk_info_view_apply_lang (PulsDiskInfoView *self)
{
    if (!PULS_IS_DISK_INFO_VIEW (self))
        return;

    update_frame_title (GTK_FRAME (self->health_frame),     _(PULS_STR_SECTION_HEALTH));
    update_frame_title (GTK_FRAME (self->identity_frame),   _(PULS_STR_SECTION_DRIVE_INFO));
    update_frame_title (GTK_FRAME (self->partitions_frame), _(PULS_STR_SECTION_PARTITIONS));
    update_frame_title (GTK_FRAME (self->diag_frame),       _(PULS_STR_SECTION_DIAGNOSTICS));
    update_frame_title (GTK_FRAME (self->io_graph_frame),   _(PULS_STR_SECTION_IO_ACTIVITY));
    update_frame_title (GTK_FRAME (self->bench_frame),      _(PULS_STR_SECTION_BENCHMARK));
    update_frame_title (GTK_FRAME (self->smart_frame),      _(PULS_STR_SECTION_SMART));
    update_frame_title (GTK_FRAME (self->nvme_frame),       _(PULS_STR_SECTION_NVME));
    update_frame_title (GTK_FRAME (self->surface_frame),    _(PULS_STR_SECTION_SURFACE_SCAN));
    update_frame_title (GTK_FRAME (self->seek_frame),       _(PULS_STR_SECTION_SEEK_LATENCY));

    if (self->model_key_label)
        gtk_label_set_text (GTK_LABEL (self->model_key_label), _(PULS_STR_FIELD_MODEL));
    if (self->mount_points_key_label)
        gtk_label_set_text (GTK_LABEL (self->mount_points_key_label), _(PULS_STR_FIELD_MOUNT_POINTS));

    update_key_label (self->firmware_label,         PULS_STR_FIELD_FIRMWARE);
    update_key_label (self->serial_label,           PULS_STR_FIELD_SERIAL);
    update_key_label (self->interface_label,        PULS_STR_FIELD_INTERFACE);
    update_key_label (self->transfer_mode_label,    PULS_STR_FIELD_TRANSFER_MODE);
    update_key_label (self->standard_label,         PULS_STR_FIELD_STANDARD);
    update_key_label (self->capacity_label,         PULS_STR_FIELD_CAPACITY);
    update_key_label (self->rotation_label,         PULS_STR_FIELD_TYPE);
    update_key_label (self->features_label,         PULS_STR_FIELD_FEATURES);
    update_key_label (self->power_hours_label,      PULS_STR_FIELD_POWER_HOURS);
    update_key_label (self->power_cycles_label,     PULS_STR_FIELD_POWER_CYCLES);
    update_key_label (self->total_read_label,       PULS_STR_FIELD_TOTAL_READS);
    update_key_label (self->total_written_label,    PULS_STR_FIELD_TOTAL_WRITES);
    update_key_label (self->sector_size_label,      PULS_STR_FIELD_SECTOR_SIZE);
    update_key_label (self->form_factor_label,      PULS_STR_FIELD_FORM_FACTOR);
    update_key_label (self->rotation_rate_label,    PULS_STR_FIELD_ROTATION_RATE);
    update_key_label (self->device_path_label,      PULS_STR_FIELD_DEVICE_PATH);
    update_key_label (self->wear_level_label,       PULS_STR_FIELD_WEAR_LEVEL);
    update_key_label (self->unsafe_shutdowns_label, PULS_STR_FIELD_UNSAFE_SHUTDOWNS);
    update_key_label (self->io_scheduler_label,     PULS_STR_FIELD_IO_SCHEDULER);
    update_key_label (self->read_ahead_label,       PULS_STR_FIELD_READ_AHEAD);
    update_key_label (self->write_cache_label,      PULS_STR_FIELD_WRITE_CACHE);
    update_key_label (self->trim_support_label,     PULS_STR_FIELD_TRIM_SUPPORT);
    update_key_label (self->buffer_size_label,      PULS_STR_FIELD_BUFFER_SIZE);
    update_key_label (self->error_count_label,      PULS_STR_FIELD_ERROR_COUNT);
    update_key_label (self->apm_label,              PULS_STR_FIELD_APM_LEVEL);
    update_key_label (self->aam_label,              PULS_STR_FIELD_AAM_LEVEL);
    update_key_label (self->spin_up_label,          PULS_STR_FIELD_SPIN_UP_TIME);

    PulsStringId nvme_str_ids[] = {
        PULS_STR_NVME_CRITICAL_WARNING,
        PULS_STR_NVME_AVAIL_SPARE,
        PULS_STR_NVME_AVAIL_SPARE_THRESH,
        PULS_STR_NVME_PCT_USED,
        PULS_STR_NVME_DATA_UNITS_READ,
        PULS_STR_NVME_DATA_UNITS_WRITTEN,
        PULS_STR_NVME_HOST_READ_CMDS,
        PULS_STR_NVME_HOST_WRITE_CMDS,
        PULS_STR_NVME_CTRL_BUSY_TIME,
        PULS_STR_NVME_POWER_CYCLES,
        PULS_STR_NVME_POWER_ON_HOURS,
        PULS_STR_NVME_UNSAFE_SHUTDOWNS,
        PULS_STR_NVME_MEDIA_ERRORS,
        PULS_STR_NVME_ERROR_LOG_ENTRIES
    };
    for (gint i = 0; i < 14; i++) {
        update_key_label (self->nvme_labels[i], nvme_str_ids[i]);
    }

    gtk_button_set_label (GTK_BUTTON (self->short_test_btn),    _(PULS_STR_BTN_SHORT_TEST));
    gtk_button_set_label (GTK_BUTTON (self->long_test_btn),     _(PULS_STR_BTN_LONG_TEST));
    gtk_button_set_label (GTK_BUTTON (self->abort_test_btn),    _(PULS_STR_BTN_ABORT_TEST));
    gtk_button_set_label (GTK_BUTTON (self->bench_start_btn),   _(PULS_STR_BTN_START_BENCH));
    gtk_button_set_label (GTK_BUTTON (self->bench_stop_btn),    _(PULS_STR_BTN_STOP_BENCH));
    gtk_button_set_label (GTK_BUTTON (self->surface_start_btn), _(PULS_STR_BTN_START_SURFACE));
    gtk_button_set_label (GTK_BUTTON (self->surface_stop_btn),  _(PULS_STR_BTN_STOP_SURFACE));
    gtk_button_set_label (GTK_BUTTON (self->seek_start_btn),    _(PULS_STR_BTN_SEEK_LATENCY));
    gtk_button_set_label (GTK_BUTTON (self->fix_disk_btn),      _(PULS_STR_BTN_FIX_DISK));

    puls_health_indicator_apply_lang (PULS_HEALTH_INDICATOR (self->health_indicator));
    puls_temperature_widget_apply_lang (PULS_TEMPERATURE_WIDGET (self->temperature_widget));
    puls_smart_table_apply_lang (PULS_SMART_TABLE (self->smart_table));
}
