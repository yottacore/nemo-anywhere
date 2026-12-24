/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-bytes.h - numbers as files store them, whatever this machine's own order.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

#ifndef NEMO_BYTES_H
#define NEMO_BYTES_H

#include <string.h>

#include <glib.h>

static inline guint16
nemo_le16 (const guint8 *p)
{
	return (guint16) (p[0] | (p[1] << 8));
}

static inline guint32
nemo_le32 (const guint8 *p)
{
	return (guint32) p[0] | ((guint32) p[1] << 8) | ((guint32) p[2] << 16) | ((guint32) p[3] << 24);
}

static inline guint16
nemo_be16 (const guint8 *p)
{
	return (guint16) ((p[0] << 8) | p[1]);
}

static inline guint32
nemo_be32 (const guint8 *p)
{
	return ((guint32) p[0] << 24) | ((guint32) p[1] << 16) | ((guint32) p[2] << 8) | (guint32) p[3];
}

static inline double
nemo_le_double (const guint8 *p)
{
	guint64 bits = nemo_le32 (p) | ((guint64) nemo_le32 (p + 4) << 32);
	double value;

	memcpy (&value, &bits, sizeof value);
	return value;
}

static inline void
nemo_put_le32 (guint8 *p, guint32 value)
{
	p[0] = (guint8) (value & 0xff);
	p[1] = (guint8) ((value >> 8) & 0xff);
	p[2] = (guint8) ((value >> 16) & 0xff);
	p[3] = (guint8) (value >> 24);
}

#endif /* NEMO_BYTES_H */
