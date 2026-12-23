#ifndef LEAFREAD_STORE_H
#define LEAFREAD_STORE_H

#include "util.h"

struct App;
struct Book;

bool store_init(struct App *a, const wchar_t *data_dir_override);
void store_shutdown(struct App *a);
void store_emit(struct App *a, const char *event, const char *fmt, ...);
void store_apply_theme(struct App *a);
struct ThemeDef *store_active_theme(struct App *a);

void store_load_config(struct App *a);
void store_save_config(struct App *a);
void store_load_library(struct App *a);
void store_save_library(struct App *a);
void store_load_book_state(struct App *a, struct Book *b);
void store_save_book_state(struct App *a, struct Book *b);

void store_mark_config_dirty(struct App *a);
void store_mark_library_dirty(struct App *a);
void store_mark_book_dirty(struct App *a);
void store_flush(struct App *a, bool force);

struct Book *store_import_file(struct App *a, const wchar_t *path, wchar_t *err, int errcap);
bool store_remove_book(struct App *a, struct Book *b);

#endif