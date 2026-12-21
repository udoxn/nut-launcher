/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 udoxn */
/* The quick links editor: a table of keyword / name / type / URL or command.
 * Every accepted change is saved at once. */
#include "nut.h"
#include <string.h>

enum { COL_KEYWORD, COL_NAME, COL_TYPE, COL_TYPE_LABEL, COL_TARGET, N_COLS };

typedef struct {
  GtkListStore *store;
  GtkWidget *view, *status;
} Editor;

static const char *
type_label (NutLinkType t)
{
  switch (t)
    {
    case NUT_LINK_URL: return _("Web page");
    case NUT_LINK_COMMAND: return _("Command");
    case NUT_LINK_TERMINAL: return _("Command in a terminal");
    }
  return "";
}

/* all rows; `skip` (may be NULL) is left out, for duplicate checks */
static GPtrArray *
collect (Editor *e, GtkTreeIter *skip)
{
  GPtrArray *a = nut_links_new_array ();
  GtkTreeIter it;
  GtkTreeModel *m = GTK_TREE_MODEL (e->store);
  GtkTreePath *skip_path = skip ? gtk_tree_model_get_path (m, skip) : NULL;
  for (gboolean ok = gtk_tree_model_get_iter_first (m, &it); ok; ok = gtk_tree_model_iter_next (m, &it))
    {
      GtkTreePath *p = gtk_tree_model_get_path (m, &it);
      gboolean same = skip_path && gtk_tree_path_compare (p, skip_path) == 0;
      gtk_tree_path_free (p);
      if (same)
        continue;
      char *kw, *name, *target;
      int type;
      gtk_tree_model_get (m, &it, COL_KEYWORD, &kw, COL_NAME, &name, COL_TYPE, &type, COL_TARGET, &target, -1);
      g_ptr_array_add (a, nut_link_new (kw, name, type, target));
      g_free (kw);
      g_free (name);
      g_free (target);
    }
  gtk_tree_path_free (skip_path);
  return a;
}

static void
save (Editor *e)
{
  GPtrArray *a = collect (e, NULL);
  if (!nut_links_save (a))
    gtk_label_set_text (GTK_LABEL (e->status), _("Could not save the quick links"));
  g_ptr_array_unref (a);
}

static void
on_keyword_edited (GtkCellRendererText *c, char *path, char *text, Editor *e)
{
  GtkTreeIter it;
  if (!gtk_tree_model_get_iter_from_string (GTK_TREE_MODEL (e->store), &it, path))
    return;
  char *kw = g_strstrip (g_strdup (text));
  GPtrArray *others = collect (e, &it);
  const char *why = NULL;
  if (nut_link_keyword_ok (kw, others, &why))
    {
      char *name;
      gtk_tree_model_get (GTK_TREE_MODEL (e->store), &it, COL_NAME, &name, -1);
      gtk_list_store_set (e->store, &it, COL_KEYWORD, kw, -1);
      if (!name || !*name)
        gtk_list_store_set (e->store, &it, COL_NAME, kw, -1);
      g_free (name);
      gtk_label_set_text (GTK_LABEL (e->status), "");
      save (e);
    }
  else
    gtk_label_set_text (GTK_LABEL (e->status), why);
  g_ptr_array_unref (others);
  g_free (kw);
}

static void
on_name_edited (GtkCellRendererText *c, char *path, char *text, Editor *e)
{
  GtkTreeIter it;
  if (gtk_tree_model_get_iter_from_string (GTK_TREE_MODEL (e->store), &it, path))
    {
      gtk_list_store_set (e->store, &it, COL_NAME, g_strstrip (text), -1);
      save (e);
    }
}

static void
on_target_edited (GtkCellRendererText *c, char *path, char *text, Editor *e)
{
  GtkTreeIter it;
  if (gtk_tree_model_get_iter_from_string (GTK_TREE_MODEL (e->store), &it, path))
    {
      gtk_list_store_set (e->store, &it, COL_TARGET, g_strstrip (text), -1);
      gtk_label_set_text (GTK_LABEL (e->status), *text ? "" : _("Enter a URL or a command"));
      save (e);
    }
}

static void
on_type_changed (GtkCellRendererCombo *c, char *path, GtkTreeIter *choice, Editor *e)
{
  GtkTreeModel *types;
  g_object_get (c, "model", &types, NULL);
  int t;
  gtk_tree_model_get (types, choice, 0, &t, -1);
  g_object_unref (types);
  GtkTreeIter it;
  if (gtk_tree_model_get_iter_from_string (GTK_TREE_MODEL (e->store), &it, path))
    {
      gtk_list_store_set (e->store, &it, COL_TYPE, t, COL_TYPE_LABEL, type_label (t), -1);
      save (e);
    }
}

static void
on_add (GtkButton *b, Editor *e)
{
  GtkTreeIter it;
  gtk_list_store_append (e->store, &it);
  gtk_list_store_set (e->store, &it, COL_KEYWORD, "", COL_NAME, "", COL_TYPE, NUT_LINK_URL,
                      COL_TYPE_LABEL, type_label (NUT_LINK_URL), COL_TARGET, "", -1);
  GtkTreePath *p = gtk_tree_model_get_path (GTK_TREE_MODEL (e->store), &it);
  /* start with the keyword */
  gtk_tree_view_set_cursor (GTK_TREE_VIEW (e->view), p, gtk_tree_view_get_column (GTK_TREE_VIEW (e->view), 0),
                            TRUE);
  gtk_tree_path_free (p);
  gtk_label_set_text (GTK_LABEL (e->status), _("Enter a keyword, a name and a URL or command"));
}

static void
on_remove (GtkButton *b, Editor *e)
{
  GtkTreeIter it;
  if (gtk_tree_selection_get_selected (gtk_tree_view_get_selection (GTK_TREE_VIEW (e->view)), NULL, &it))
    {
      gtk_list_store_remove (e->store, &it);
      save (e);
    }
}

static GtkTreeViewColumn *
text_column (Editor *e, const char *title, int col, GCallback edited, int min_width)
{
  GtkCellRenderer *r = gtk_cell_renderer_text_new ();
  g_object_set (r, "editable", TRUE, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
  g_signal_connect (r, "edited", edited, e);
  GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes (title, r, "text", col, NULL);
  gtk_tree_view_column_set_resizable (c, TRUE);
  gtk_tree_view_column_set_min_width (c, min_width);
  gtk_tree_view_column_set_expand (c, col == COL_TARGET);
  gtk_tree_view_append_column (GTK_TREE_VIEW (e->view), c);
  return c;
}

GtkWidget *
nut_links_editor_new (GtkWindow *parent)
{
  Editor *e = g_new0 (Editor, 1);
  GtkWidget *d = gtk_dialog_new_with_buttons (_("Quick links"), parent, GTK_DIALOG_DESTROY_WITH_PARENT,
                                              _("_Close"), GTK_RESPONSE_CLOSE, NULL);
  gtk_window_set_default_size (GTK_WINDOW (d), 760, 380);
  g_signal_connect (d, "response", G_CALLBACK (gtk_widget_destroy), NULL);
  g_object_set_data_full (G_OBJECT (d), "nut-editor", e, g_free);

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  gtk_container_set_border_width (GTK_CONTAINER (box), 12);
  gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (d))), box, TRUE, TRUE, 0);

  GtkWidget *intro = gtk_label_new (
    /* xgettext:no-c-format */
    _("Type the keyword and then the words in the launcher, e.g. “gh nut-launcher”. "
      "%s in the URL or command is replaced with those words; without %s the keyword alone opens it."));
  gtk_label_set_xalign (GTK_LABEL (intro), 0);
  gtk_label_set_line_wrap (GTK_LABEL (intro), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (intro), 80);
  gtk_box_pack_start (GTK_BOX (box), intro, FALSE, FALSE, 0);

  e->store = gtk_list_store_new (N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING);
  GPtrArray *links = nut_links_get ();
  for (guint i = 0; i < links->len; i++)
    {
      NutLink *k = links->pdata[i];
      gtk_list_store_insert_with_values (e->store, NULL, -1, COL_KEYWORD, k->keyword, COL_NAME, k->name,
                                         COL_TYPE, k->type, COL_TYPE_LABEL, type_label (k->type),
                                         COL_TARGET, k->target, -1);
    }

  e->view = gtk_tree_view_new_with_model (GTK_TREE_MODEL (e->store));
  g_object_unref (e->store); /* the view keeps it */
  gtk_tree_view_set_grid_lines (GTK_TREE_VIEW (e->view), GTK_TREE_VIEW_GRID_LINES_HORIZONTAL);
  text_column (e, _("Keyword"), COL_KEYWORD, G_CALLBACK (on_keyword_edited), 90);
  text_column (e, _("Name"), COL_NAME, G_CALLBACK (on_name_edited), 150);

  GtkListStore *types = gtk_list_store_new (2, G_TYPE_INT, G_TYPE_STRING);
  for (int t = NUT_LINK_URL; t <= NUT_LINK_TERMINAL; t++)
    gtk_list_store_insert_with_values (types, NULL, -1, 0, t, 1, type_label (t), -1);
  GtkCellRenderer *combo = gtk_cell_renderer_combo_new ();
  g_object_set (combo, "model", types, "text-column", 1, "has-entry", FALSE, "editable", TRUE, NULL);
  g_object_unref (types);
  g_signal_connect (combo, "changed", G_CALLBACK (on_type_changed), e);
  GtkTreeViewColumn *tc = gtk_tree_view_column_new_with_attributes (_("Type"), combo, "text", COL_TYPE_LABEL, NULL);
  gtk_tree_view_column_set_resizable (tc, TRUE);
  gtk_tree_view_append_column (GTK_TREE_VIEW (e->view), tc);

  text_column (e, _("URL or command"), COL_TARGET, G_CALLBACK (on_target_edited), 200);

  GtkWidget *sw = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (sw), GTK_SHADOW_IN);
  gtk_container_add (GTK_CONTAINER (sw), e->view);
  gtk_box_pack_start (GTK_BOX (box), sw, TRUE, TRUE, 0);

  GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *add = gtk_button_new_with_mnemonic (_("_Add"));
  GtkWidget *rm = gtk_button_new_with_mnemonic (_("_Remove"));
  g_signal_connect (add, "clicked", G_CALLBACK (on_add), e);
  g_signal_connect (rm, "clicked", G_CALLBACK (on_remove), e);
  gtk_box_pack_start (GTK_BOX (row), add, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (row), rm, FALSE, FALSE, 0);
  e->status = gtk_label_new ("");
  gtk_label_set_xalign (GTK_LABEL (e->status), 0);
  gtk_label_set_ellipsize (GTK_LABEL (e->status), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class (gtk_widget_get_style_context (e->status), "dim-label");
  gtk_box_pack_start (GTK_BOX (row), e->status, TRUE, TRUE, 6);
  gtk_box_pack_start (GTK_BOX (box), row, FALSE, FALSE, 0);

  gtk_widget_show_all (box);
  return d;
}
