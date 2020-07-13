//
// Created by chris on 7/11/20.
//

#include <libgb/gb.h>
#include <libgb/cartridge.h>


#include <gtk/gtk.h>

#include <stdlib.h>
#include <stdio.h>
#include <assert.h>


typedef struct emulator
{
    struct {
        GtkBuilder            *builder ;
        GtkApplication        *app;
        GtkApplicationWindow  *root_window;

        /* display */
        GtkLabel              *cartridge;
        GtkLabel *register_af;
        GtkLabel *register_bc;
        GtkLabel *register_de;
        GtkLabel *register_hl;
        GtkLabel *register_pc;
        GtkLabel *register_sp;

        /* controls */
        GtkButton  *ctl_step;
        GtkButton  *ctl_run;

        /* debug */
        GtkTextView *dbg_log;
    } ui;

    struct {
        bool running;
        uint64_t steps;
    } state;

    gb_console_t *console;
} emulator;

static void gemu_ui_debug_log(void *data, const char* msg)
{
    emulator *ctx = data;
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(ctx->ui.dbg_log);

    if(gtk_text_buffer_get_line_count(buffer) >= 100)
    {
        GtkTextIter start;
        GtkTextIter eol;
        GtkTextIter end;

        gtk_text_buffer_get_start_iter(buffer, &start);
        gtk_text_buffer_get_iter_at_line(buffer, &eol, 1);
        gtk_text_buffer_delete(buffer, &start, &eol);

        /* deleting the line seems to muck with the end marker, so reset it */
        gtk_text_buffer_get_end_iter(buffer, &end);
        gtk_text_buffer_move_mark_by_name(buffer, "end", &end);
    }

    GtkTextIter iter;
    gtk_text_buffer_get_end_iter(buffer, &iter);
    gtk_text_buffer_insert(buffer, &iter, msg, -1);

    GtkTextMark *mark = gtk_text_buffer_get_mark(buffer, "end");
    assert(mark != NULL);

    gtk_text_view_scroll_to_mark(ctx->ui.dbg_log, mark, 0.0, true, 0.0, 1.0);
}

static void gemu_ui_update_registers(emulator *ctx)
{
    gtk_label_set_label(ctx->ui.register_af, g_strdup_printf("0x%04X", gb_console_get_register_af(ctx->console)));
    gtk_label_set_label(ctx->ui.register_bc, g_strdup_printf("0x%04X", gb_console_get_register_bc(ctx->console)));
    gtk_label_set_label(ctx->ui.register_de, g_strdup_printf("0x%04X", gb_console_get_register_de(ctx->console)));
    gtk_label_set_label(ctx->ui.register_hl, g_strdup_printf("0x%04X", gb_console_get_register_hl(ctx->console)));
    gtk_label_set_label(ctx->ui.register_pc, g_strdup_printf("0x%04X", gb_console_get_register_pc(ctx->console)));
    gtk_label_set_label(ctx->ui.register_sp, g_strdup_printf("0x%04X", gb_console_get_register_sp(ctx->console)));
}

static void gemu_ui_update_cartridge(emulator *ctx)
{
    gtk_label_set_label(ctx->ui.cartridge, gb_cartridge_filename(ctx->console));
}

static void gemu_ui_update(emulator *ctx)
{
    gemu_ui_update_cartridge(ctx);
    gemu_ui_update_registers(ctx);
}

static void gemu_console_step(emulator *ctx)
{
    gb_console_step(ctx->console);
    ctx->state.steps++;
}

static void gemu_ui_ctl_step_clicked(GtkButton *btn, gpointer data)
{
    emulator *ctx = data;

    gb_console_step(ctx->console);

    gemu_ui_update(ctx);
}

static gint gemu_ui_tick(GtkWidget *widget, GdkFrameClock *frame_clock, gpointer data)
{
    emulator *ctx = data;

    if(!ctx->state.running)
    {
        gtk_button_set_label(ctx->ui.ctl_run, "run");
        gtk_widget_set_sensitive(GTK_WIDGET(ctx->ui.ctl_step), true);
        return G_SOURCE_REMOVE;
    }


    gemu_console_step(ctx);
    gemu_ui_update(ctx);

    return G_SOURCE_CONTINUE;
}

static void gemu_ui_ctl_run_clicked(GtkButton *btn, gpointer data)
{
    emulator *ctx = data;

    if(ctx->state.running)
    {
        ctx->state.running = false;
        return;
    }


    ctx->state.running = true;

    gtk_button_set_label(ctx->ui.ctl_run, "pause");
    gtk_widget_set_sensitive(GTK_WIDGET(ctx->ui.ctl_step), false);
    gtk_widget_add_tick_callback(GTK_WIDGET(ctx->ui.root_window), gemu_ui_tick, ctx, NULL);

}

static void gemu_ui_init_logview(emulator *ctx)
{
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(ctx->ui.dbg_log);
    GtkTextIter iter = {0};

    gtk_text_buffer_get_end_iter(buffer, &iter);
    gtk_text_buffer_create_mark(buffer, "end", &iter, false);
}

static void gemu_ui_init(emulator *ctx)
{
    assert(ctx->ui.app != NULL);

    /* create thew builder, and wire up the app */
    ctx->ui.builder = gtk_builder_new();
    gtk_builder_set_application(ctx->ui.builder, ctx->ui.app);

    { /* parse and load the UI description */
        GError *err = NULL;
        if (!gtk_builder_add_from_file(ctx->ui.builder, "../../share/console.ui", &err))
        {
            g_printerr("error loading file: %s\n", err->message);
            g_clear_error(&err);
            return;
        }
    }

    { /* find UI components */

        /* misc ui */
        ctx->ui.root_window = GTK_APPLICATION_WINDOW(gtk_builder_get_object(ctx->ui.builder, "gemu_console_window"));
        ctx->ui.cartridge = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_cartridge_name"));

        /* registers */
        ctx->ui.register_af = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_af"));
        ctx->ui.register_bc = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_bc"));
        ctx->ui.register_de = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_de"));
        ctx->ui.register_hl = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_hl"));
        ctx->ui.register_pc = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_pc"));
        ctx->ui.register_sp = GTK_LABEL(gtk_builder_get_object(ctx->ui.builder, "gemu_ui_register_sp"));

        /* ctl */
        ctx->ui.ctl_step = GTK_BUTTON(gtk_builder_get_object(ctx->ui.builder, "gemu_ctl_step"));
        ctx->ui.ctl_run = GTK_BUTTON(gtk_builder_get_object(ctx->ui.builder, "gemu_ctl_run"));

        /* dbg */
        ctx->ui.dbg_log = GTK_TEXT_VIEW(gtk_builder_get_object(ctx->ui.builder, "gemu_instruction_log_view"));
    }

    { /* register callbacks */
        g_signal_connect(ctx->ui.ctl_step, "clicked", G_CALLBACK(gemu_ui_ctl_step_clicked), ctx);
        g_signal_connect(ctx->ui.ctl_run, "clicked", G_CALLBACK(gemu_ui_ctl_run_clicked), ctx);
    }

    /*
     * install emulator callbacks
     */
    gb_console_set_log_cb(ctx->console, gemu_ui_debug_log, ctx);

    /* make sure that the application runs for atleast as long as the root window is open */
    gtk_window_set_application(GTK_WINDOW(ctx->ui.root_window), ctx->ui.app);


    gemu_ui_init_logview(ctx);


    /* set the initial state of the cartridge and registers */
    gemu_ui_update(ctx);
}

void activate(GtkApplication *app, gpointer data)
{
    emulator *ctx = data;

    gemu_ui_init(ctx);
    gtk_widget_show_all(GTK_WIDGET(ctx->ui.root_window));
}

int main(int argc, char **argv)
{
    GtkApplication *app = gtk_application_new("com.guiney.gemu", G_APPLICATION_FLAGS_NONE);


    emulator ctx = {
        .ui = {
            .app = app,
        },
        .console = gb_console_new(argv[1]),
    };

    g_signal_connect(app, "activate", G_CALLBACK(activate), &ctx);

    int status = g_application_run(G_APPLICATION(app), 0, NULL);

    g_object_unref(app);

    return status;
}