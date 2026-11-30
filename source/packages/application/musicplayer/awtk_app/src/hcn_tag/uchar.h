/*
 * Copyright 2008-2013 Various Authors
 * Copyright 2004-2005 Timo Hirvonen
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#ifndef HCN_TAG_UCHAR_H
#define HCN_TAG_UCHAR_H

#include <stddef.h>
#include <stdbool.h>

typedef unsigned int uchar;

extern const char hex_tab[16];

#define U_INVALID_MASK 0x10000000U

static inline int u_is_unicode(uchar uch)
{
	return uch <= 0x0010ffffU;
}

static inline int u_char_size(uchar uch)
{
	if (uch <= 0x0000007fU) {
		return 1;
	} else if (uch <= 0x000007ffU) {
		return 2;
	} else if (uch <= 0x0000ffffU) {
		return 3;
	} else if (uch <= 0x0010ffffU) {
		return 4;
	} else {
		return 1;
	}
}

int u_char_width(uchar uch);

int u_is_valid(const char *str);

extern const char * const utf8_skip;
static inline char *u_next_char(const char *str)
{
	return (char *) (str + utf8_skip[*((const unsigned char *) str)]);
}

size_t u_strlen(const char *str);

size_t u_strlen_safe(const char *str);

int u_str_width(const char *str);

int u_print_size(uchar uch);

int u_str_print_size(const char *str);

int u_str_nwidth(const char *str, int len);

char *u_strchr(const char *str, uchar uch);

void u_prev_char_pos(const char *str, int *idx);

uchar u_get_char(const char *str, int *idx);

void u_set_char_raw(char *str, int *idx, uchar uch);
void u_set_char(char *str, size_t *idx, uchar uch);

size_t u_copy_chars(char *dst, const char *src, int *width);

int u_to_ascii(char *dst, const char *src, int len);

void u_to_utf8(char *dst, const char *src);

int u_skip_chars(const char *str, int *width, bool overskip);

char *u_casefold(const char *str);

int u_strcase_equal(const char *str1, const char *str2);

int u_strncase_equal(const char *str1, const char *str2, size_t len);

int u_strncase_equal_base(const char *str1, const char *str2, size_t len);

char *u_strcasestr(const char *haystack, const char *needle);

char *u_strcasestr_base(const char *haystack, const char *needle);

char *u_strcasestr_filename(const char *haystack, const char *needle);

#endif
