/* @@@LICENSE
*
* Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*
* LICENSE@@@ */

#ifndef OFONO_PHONEBOOK_H_
#define OFONO_PHONEBOOK_H_

#include <glib.h>

/*
 * The SIM's own phonebook, org.ofono.Phonebook: its records, each with the
 * index ofono gives it, and writing them. ofono reads the SIM when first
 * asked, so the first call can take a while.
 */

enum ofono_phonebook_error {
	OFONO_PHONEBOOK_ERROR_NONE = 0,
	OFONO_PHONEBOOK_ERROR_FAILED,
	/* another write, or the first read, is under way */
	OFONO_PHONEBOOK_ERROR_BUSY,
	/* no record is free */
	OFONO_PHONEBOOK_ERROR_FULL,
	/* no entry has that index */
	OFONO_PHONEBOOK_ERROR_NOT_FOUND,
	/* the name or number does not fit a record, or is not one */
	OFONO_PHONEBOOK_ERROR_INVALID,
	/* the SIM, or ofono's driver for it, cannot write */
	OFONO_PHONEBOOK_ERROR_NOT_SUPPORTED,
	/* the phonebook went away before ofono answered */
	OFONO_PHONEBOOK_ERROR_GONE,
};

/* An ofono error's D-Bus name, such as "org.ofono.Error.NotFound": -> the
 * error; NULL or a name it does not know is OFONO_PHONEBOOK_ERROR_FAILED */
enum ofono_phonebook_error ofono_phonebook_error_from_name(const char *name);

struct ofono_phonebook_entry {
	guint index;
	gchar *name;		/* "" for none */
	gchar *number;		/* "" for none; '+' for an international one */
	gchar *additional_number;	/* NULL for none */
	gchar *second_name;
	gchar *email;
};

/* -1 for what ofono did not say */
struct ofono_phonebook_properties {
	int used;
	int capacity;
	int name_length;
	int number_length;
};

typedef void (*ofono_phonebook_properties_cb)(enum ofono_phonebook_error error,
											  const struct ofono_phonebook_properties *properties, void *data);
/* entries: struct ofono_phonebook_entry*, in index order; NULL on an error.
 * Freed after the callback. */
typedef void (*ofono_phonebook_entries_cb)(enum ofono_phonebook_error error, GPtrArray *entries, void *data);
/* index: the entry's, for a new one the one ofono chose; 0 on an error */
typedef void (*ofono_phonebook_write_cb)(enum ofono_phonebook_error error, guint index, void *data);

struct ofono_phonebook;

struct ofono_phonebook* ofono_phonebook_create(const gchar *path);

/* What is still waiting for ofono gets OFONO_PHONEBOOK_ERROR_GONE, after
 * this returns. */
void ofono_phonebook_free(struct ofono_phonebook *pb);

void ofono_phonebook_get_properties(struct ofono_phonebook *pb, ofono_phonebook_properties_cb cb, void *data);
void ofono_phonebook_get_entries(struct ofono_phonebook *pb, ofono_phonebook_entries_cb cb, void *data);

/* Into the free record ofono picks: the callback has its index */
void ofono_phonebook_add_entry(struct ofono_phonebook *pb, const char *name, const char *number,
							   ofono_phonebook_write_cb cb, void *data);
void ofono_phonebook_update_entry(struct ofono_phonebook *pb, guint index, const char *name,
								  const char *number, ofono_phonebook_write_cb cb, void *data);
void ofono_phonebook_delete_entry(struct ofono_phonebook *pb, guint index,
								  ofono_phonebook_write_cb cb, void *data);

#endif

// vim:ts=4:sw=4:noexpandtab
