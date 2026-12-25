#pragma once

/* Black panel with a title and wrapped text, without the engine. */
void lcd7b_message(const char *title, const char *text);
/* Sys_Error's text, shown for a while before the restart. */
void xash_fatal_message(const char *text);
/* The picture changed its size: keep the mouse cursor where it was. */
void lcd7b_cursor_resized(float scale_x, float scale_y);
/* Console variables and commands of input_lcd7b.c. */
void lcd7b_register_input(void);
void xash_read_ahead(bool on); // of the second cache
