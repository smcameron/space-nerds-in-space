/*
	Copyright (C) 2026 Stephen M. Cameron
	Author: Stephen M. Cameron

	This file is part of Spacenerds In Space.

	Spacenerds in Space is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Spacenerds in Space is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Spacenerds in Space; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
*/

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "snis_scram.h"

#define SHA256_BLOCK_LEN 64

static const uint32_t sha256_k[64] = {
	0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
	0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
	0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
	0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
	0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
	0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
	0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
	0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
	0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
	0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
	0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
	0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
	0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
	0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
	0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
	0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static inline uint32_t rotr32(uint32_t x, unsigned int n)
{
	return (x >> n) | (x << (32U - n));
}

static inline uint32_t load_be32(const uint8_t *p)
{
	return ((uint32_t) p[0] << 24) |
	       ((uint32_t) p[1] << 16) |
	       ((uint32_t) p[2] << 8) |
	       (uint32_t) p[3];
}

static inline void store_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t) ((v >> 24) & 0xffU);
	p[1] = (uint8_t) ((v >> 16) & 0xffU);
	p[2] = (uint8_t) ((v >> 8) & 0xffU);
	p[3] = (uint8_t) (v & 0xffU);
}

static inline void store_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t) ((v >> 8) & 0xffU);
	p[1] = (uint8_t) (v & 0xffU);
}

void snis_scram_memzero(void *buf, size_t len)
{
	volatile uint8_t *p = (volatile uint8_t *) buf;

	while (len-- > 0)
		*p++ = 0;
}

int snis_scram_consttime_eq(const uint8_t *a, const uint8_t *b, size_t len)
{
	uint8_t diff = 0;
	size_t i;

	for (i = 0; i < len; i++)
		diff |= (uint8_t) (a[i] ^ b[i]);
	return diff == 0;
}

static void sha256_transform(uint32_t state[8], const uint8_t block[SHA256_BLOCK_LEN])
{
	uint32_t w[64];
	uint32_t a, b, c, d, e, f, g, h;
	uint32_t s0, s1, ch, maj, temp1, temp2;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = load_be32(&block[i * 4]);
	for (i = 16; i < 64; i++) {
		s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	a = state[0];
	b = state[1];
	c = state[2];
	d = state[3];
	e = state[4];
	f = state[5];
	g = state[6];
	h = state[7];

	for (i = 0; i < 64; i++) {
		s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		ch = (e & f) ^ ((~e) & g);
		temp1 = h + s1 + ch + sha256_k[i] + w[i];
		s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		maj = (a & b) ^ (a & c) ^ (b & c);
		temp2 = s0 + maj;

		h = g;
		g = f;
		f = e;
		e = d + temp1;
		d = c;
		c = b;
		b = a;
		a = temp1 + temp2;
	}

	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
	state[5] += f;
	state[6] += g;
	state[7] += h;

	snis_scram_memzero(w, sizeof(w));
}

void snis_sha256_init(struct snis_sha256_ctx *ctx)
{
	ctx->state[0] = 0x6a09e667U;
	ctx->state[1] = 0xbb67ae85U;
	ctx->state[2] = 0x3c6ef372U;
	ctx->state[3] = 0xa54ff53aU;
	ctx->state[4] = 0x510e527fU;
	ctx->state[5] = 0x9b05688cU;
	ctx->state[6] = 0x1f83d9abU;
	ctx->state[7] = 0x5be0cd19U;
	ctx->bitcount = 0;
	ctx->buffer_len = 0;
}

void snis_sha256_update(struct snis_sha256_ctx *ctx, const uint8_t *data, size_t len)
{
	size_t space;

	if (len == 0)
		return;

	ctx->bitcount += (uint64_t) len * 8U;

	if (ctx->buffer_len > 0) {
		space = SHA256_BLOCK_LEN - ctx->buffer_len;
		if (len < space) {
			memcpy(&ctx->buffer[ctx->buffer_len], data, len);
			ctx->buffer_len += len;
			return;
		}
		memcpy(&ctx->buffer[ctx->buffer_len], data, space);
		sha256_transform(ctx->state, ctx->buffer);
		data += space;
		len -= space;
		ctx->buffer_len = 0;
	}

	while (len >= SHA256_BLOCK_LEN) {
		sha256_transform(ctx->state, data);
		data += SHA256_BLOCK_LEN;
		len -= SHA256_BLOCK_LEN;
	}

	if (len > 0) {
		memcpy(ctx->buffer, data, len);
		ctx->buffer_len = len;
	}
}

void snis_sha256_final(struct snis_sha256_ctx *ctx, uint8_t out[SNIS_SCRAM_HASH_LEN])
{
	uint8_t len_bytes[8];
	int i;

	store_be32(&len_bytes[0], (uint32_t) (ctx->bitcount >> 32));
	store_be32(&len_bytes[4], (uint32_t) (ctx->bitcount & 0xffffffffU));

	ctx->buffer[ctx->buffer_len++] = 0x80;
	if (ctx->buffer_len > 56) {
		memset(&ctx->buffer[ctx->buffer_len], 0, SHA256_BLOCK_LEN - ctx->buffer_len);
		sha256_transform(ctx->state, ctx->buffer);
		ctx->buffer_len = 0;
	}
	memset(&ctx->buffer[ctx->buffer_len], 0, 56 - ctx->buffer_len);
	memcpy(&ctx->buffer[56], len_bytes, 8);
	sha256_transform(ctx->state, ctx->buffer);

	for (i = 0; i < 8; i++)
		store_be32(&out[i * 4], ctx->state[i]);

	snis_scram_memzero(ctx, sizeof(*ctx));
}

void snis_sha256(const uint8_t *data, size_t len, uint8_t out[SNIS_SCRAM_HASH_LEN])
{
	struct snis_sha256_ctx ctx;

	snis_sha256_init(&ctx);
	snis_sha256_update(&ctx, data, len);
	snis_sha256_final(&ctx, out);
}

static void hmac_prepare_pads(const uint8_t *key, size_t key_len,
				struct snis_sha256_ctx *ipad_base,
				struct snis_sha256_ctx *opad_base)
{
	uint8_t key_block[SHA256_BLOCK_LEN];
	uint8_t ipad[SHA256_BLOCK_LEN];
	uint8_t opad[SHA256_BLOCK_LEN];
	size_t i;

	memset(key_block, 0, sizeof(key_block));
	if (key_len > SHA256_BLOCK_LEN)
		snis_sha256(key, key_len, key_block);
	else if (key_len > 0)
		memcpy(key_block, key, key_len);

	for (i = 0; i < SHA256_BLOCK_LEN; i++) {
		ipad[i] = (uint8_t) (key_block[i] ^ 0x36U);
		opad[i] = (uint8_t) (key_block[i] ^ 0x5cU);
	}

	snis_sha256_init(ipad_base);
	snis_sha256_update(ipad_base, ipad, sizeof(ipad));

	snis_sha256_init(opad_base);
	snis_sha256_update(opad_base, opad, sizeof(opad));

	snis_scram_memzero(key_block, sizeof(key_block));
	snis_scram_memzero(ipad, sizeof(ipad));
	snis_scram_memzero(opad, sizeof(opad));
}

void snis_hmac_sha256(const uint8_t *key, size_t key_len,
			const uint8_t *data, size_t data_len,
			uint8_t out[SNIS_SCRAM_HASH_LEN])
{
	struct snis_sha256_ctx ipad_base;
	struct snis_sha256_ctx opad_base;
	uint8_t inner[SNIS_SCRAM_HASH_LEN];

	hmac_prepare_pads(key, key_len, &ipad_base, &opad_base);

	snis_sha256_update(&ipad_base, data, data_len);
	snis_sha256_final(&ipad_base, inner);

	snis_sha256_update(&opad_base, inner, sizeof(inner));
	snis_sha256_final(&opad_base, out);

	snis_scram_memzero(inner, sizeof(inner));
}

int snis_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
				const uint8_t *salt, size_t salt_len,
				uint32_t iterations, uint8_t *out, size_t out_len)
{
	struct snis_sha256_ctx ipad_base;
	struct snis_sha256_ctx opad_base;
	struct snis_sha256_ctx ctx;
	uint8_t inner[SNIS_SCRAM_HASH_LEN];
	uint8_t u[SNIS_SCRAM_HASH_LEN];
	uint8_t t[SNIS_SCRAM_HASH_LEN];
	uint8_t be_block[4];
	uint32_t block = 1;
	size_t offset = 0;
	size_t copy_len;
	uint32_t iter;
	size_t i;

	if (iterations == 0 || out_len == 0 || !out)
		return -1;
	if (salt_len > 0 && !salt)
		return -1;
	if (password_len > 0 && !password)
		return -1;

	/* Precompute inner/outer HMAC SHA-256 states once for the whole derivation. */
	hmac_prepare_pads(password, password_len, &ipad_base, &opad_base);

	while (offset < out_len) {
		store_be32(be_block, block);

		ctx = ipad_base;
		snis_sha256_update(&ctx, salt, salt_len);
		snis_sha256_update(&ctx, be_block, sizeof(be_block));
		snis_sha256_final(&ctx, inner);

		ctx = opad_base;
		snis_sha256_update(&ctx, inner, sizeof(inner));
		snis_sha256_final(&ctx, u);

		memcpy(t, u, sizeof(t));

		for (iter = 1; iter < iterations; iter++) {
			ctx = ipad_base;
			snis_sha256_update(&ctx, u, sizeof(u));
			snis_sha256_final(&ctx, inner);

			ctx = opad_base;
			snis_sha256_update(&ctx, inner, sizeof(inner));
			snis_sha256_final(&ctx, u);

			for (i = 0; i < SNIS_SCRAM_HASH_LEN; i++)
				t[i] ^= u[i];
		}

		copy_len = out_len - offset;
		if (copy_len > SNIS_SCRAM_HASH_LEN)
			copy_len = SNIS_SCRAM_HASH_LEN;
		memcpy(&out[offset], t, copy_len);
		offset += copy_len;
		block++;
	}

	snis_scram_memzero(&ipad_base, sizeof(ipad_base));
	snis_scram_memzero(&opad_base, sizeof(opad_base));
	snis_scram_memzero(&ctx, sizeof(ctx));
	snis_scram_memzero(inner, sizeof(inner));
	snis_scram_memzero(u, sizeof(u));
	snis_scram_memzero(t, sizeof(t));
	return 0;
}

int snis_scram_random_bytes(uint8_t *buf, size_t len)
{
	int fd;
	size_t offset = 0;
	ssize_t rc;

	if (!buf && len > 0)
		return -1;
	if (len == 0)
		return 0;

	fd = open("/dev/urandom", O_RDONLY);
	if (fd < 0)
		return -1;

	while (offset < len) {
		rc = read(fd, &buf[offset], len - offset);
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return -1;
		}
		if (rc == 0) {
			close(fd);
			return -1;
		}
		offset += (size_t) rc;
	}

	close(fd);
	return 0;
}

void snis_scram_format_hex(const uint8_t *in, size_t in_len, char *out, size_t out_size)
{
	static const char hexdigit[] = "0123456789abcdef";
	size_t max_bytes;
	size_t i;

	if (!out || out_size == 0)
		return;

	max_bytes = (out_size - 1) / 2;
	if (in_len > max_bytes)
		in_len = max_bytes;

	for (i = 0; i < in_len; i++) {
		out[i * 2] = hexdigit[(in[i] >> 4) & 0x0fU];
		out[i * 2 + 1] = hexdigit[in[i] & 0x0fU];
	}
	out[in_len * 2] = '\0';
}

static int hex_nibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return 10 + (c - 'a');
	if (c >= 'A' && c <= 'F')
		return 10 + (c - 'A');
	return -1;
}

int snis_scram_parse_hex(const char *hex, uint8_t *out, size_t out_len)
{
	size_t i;
	int hi, lo;

	if (!hex || (!out && out_len > 0))
		return -1;
	if (strlen(hex) != out_len * 2)
		return -1;

	for (i = 0; i < out_len; i++) {
		hi = hex_nibble(hex[i * 2]);
		lo = hex_nibble(hex[i * 2 + 1]);
		if (hi < 0 || lo < 0)
			return -1;
		out[i] = (uint8_t) ((hi << 4) | lo);
	}
	return 0;
}

void snis_scram_ship_key(const char *shipname, uint8_t ship_key[SNIS_SCRAM_SHIP_KEY_LEN])
{
	static const char prefix[] = "snis-ship-v1:";
	struct snis_sha256_ctx ctx;

	snis_sha256_init(&ctx);
	snis_sha256_update(&ctx, (const uint8_t *) prefix, sizeof(prefix) - 1);
	snis_sha256_update(&ctx, (const uint8_t *) shipname, strlen(shipname));
	snis_sha256_final(&ctx, ship_key);
}

static int valid_iterations(uint32_t iterations)
{
	return iterations >= SNIS_SCRAM_MIN_ITERATIONS &&
	       iterations <= SNIS_SCRAM_MAX_ITERATIONS;
}

int snis_scram_derive_verifier(const char *password,
				const uint8_t salt[SNIS_SCRAM_SALT_LEN],
				uint32_t iterations,
				struct snis_scram_verifier *out)
{
	static const char client_label[] = "Client Key";
	static const char server_label[] = "Server Key";
	uint8_t salted_password[SNIS_SCRAM_HASH_LEN];
	uint8_t client_key[SNIS_SCRAM_HASH_LEN];
	int rc;

	if (!password || !salt || !out || !valid_iterations(iterations))
		return -1;

	rc = snis_pbkdf2_hmac_sha256((const uint8_t *) password, strlen(password),
					salt, SNIS_SCRAM_SALT_LEN,
					iterations,
					salted_password, sizeof(salted_password));
	if (rc != 0)
		return -1;

	memcpy(out->salt, salt, SNIS_SCRAM_SALT_LEN);
	out->iterations = iterations;

	snis_hmac_sha256(salted_password, sizeof(salted_password),
			(const uint8_t *) client_label, sizeof(client_label) - 1,
			client_key);
	snis_sha256(client_key, sizeof(client_key), out->stored_key);
	snis_hmac_sha256(salted_password, sizeof(salted_password),
			(const uint8_t *) server_label, sizeof(server_label) - 1,
			out->server_key);

	snis_scram_memzero(salted_password, sizeof(salted_password));
	snis_scram_memzero(client_key, sizeof(client_key));
	return 0;
}

void snis_scram_build_auth_message(const char *shipname,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t salt[SNIS_SCRAM_SALT_LEN],
					uint32_t iterations,
					uint8_t auth_hash[SNIS_SCRAM_HASH_LEN])
{
	static const char prefix[] = "snis-scram-v1:";
	struct snis_sha256_ctx ctx;
	uint8_t be16[2];
	uint8_t be32[4];
	size_t name_len = strlen(shipname);

	store_be16(be16, (uint16_t) name_len);
	store_be32(be32, iterations);

	snis_sha256_init(&ctx);
	snis_sha256_update(&ctx, (const uint8_t *) prefix, sizeof(prefix) - 1);
	snis_sha256_update(&ctx, be16, sizeof(be16));
	snis_sha256_update(&ctx, (const uint8_t *) shipname, name_len);
	snis_sha256_update(&ctx, client_nonce, SNIS_SCRAM_NONCE_LEN);
	snis_sha256_update(&ctx, server_nonce, SNIS_SCRAM_NONCE_LEN);
	snis_sha256_update(&ctx, salt, SNIS_SCRAM_SALT_LEN);
	snis_sha256_update(&ctx, be32, sizeof(be32));
	snis_sha256_final(&ctx, auth_hash);
}

int snis_scram_client_proof(const char *shipname, const char *password,
				const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
				const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
				const uint8_t salt[SNIS_SCRAM_SALT_LEN],
				uint32_t iterations,
				uint8_t client_proof[SNIS_SCRAM_HASH_LEN],
				uint8_t expected_server_sig[SNIS_SCRAM_HASH_LEN])
{
	static const char client_label[] = "Client Key";
	static const char server_label[] = "Server Key";
	uint8_t salted_password[SNIS_SCRAM_HASH_LEN];
	uint8_t client_key[SNIS_SCRAM_HASH_LEN];
	uint8_t stored_key[SNIS_SCRAM_HASH_LEN];
	uint8_t server_key[SNIS_SCRAM_HASH_LEN];
	uint8_t auth_hash[SNIS_SCRAM_HASH_LEN];
	uint8_t client_sig[SNIS_SCRAM_HASH_LEN];
	size_t i;
	int rc;

	if (!shipname || !password || !client_nonce || !server_nonce || !salt ||
	    !client_proof || !expected_server_sig || !valid_iterations(iterations))
		return -1;

	rc = snis_pbkdf2_hmac_sha256((const uint8_t *) password, strlen(password),
					salt, SNIS_SCRAM_SALT_LEN,
					iterations,
					salted_password, sizeof(salted_password));
	if (rc != 0)
		return -1;

	snis_hmac_sha256(salted_password, sizeof(salted_password),
			(const uint8_t *) client_label, sizeof(client_label) - 1,
			client_key);
	snis_sha256(client_key, sizeof(client_key), stored_key);
	snis_hmac_sha256(salted_password, sizeof(salted_password),
			(const uint8_t *) server_label, sizeof(server_label) - 1,
			server_key);

	snis_scram_build_auth_message(shipname, client_nonce, server_nonce,
					salt, iterations, auth_hash);
	snis_hmac_sha256(stored_key, sizeof(stored_key),
			auth_hash, sizeof(auth_hash), client_sig);

	for (i = 0; i < SNIS_SCRAM_HASH_LEN; i++)
		client_proof[i] = (uint8_t) (client_key[i] ^ client_sig[i]);

	snis_hmac_sha256(server_key, sizeof(server_key),
			auth_hash, sizeof(auth_hash), expected_server_sig);

	snis_scram_memzero(salted_password, sizeof(salted_password));
	snis_scram_memzero(client_key, sizeof(client_key));
	snis_scram_memzero(stored_key, sizeof(stored_key));
	snis_scram_memzero(server_key, sizeof(server_key));
	snis_scram_memzero(auth_hash, sizeof(auth_hash));
	snis_scram_memzero(client_sig, sizeof(client_sig));
	return 0;
}

int snis_scram_verify_client_proof(const char *shipname,
					const struct snis_scram_verifier *verifier,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t client_proof[SNIS_SCRAM_HASH_LEN],
					uint8_t server_sig[SNIS_SCRAM_HASH_LEN])
{
	uint8_t auth_hash[SNIS_SCRAM_HASH_LEN];
	uint8_t client_sig[SNIS_SCRAM_HASH_LEN];
	uint8_t recovered_client_key[SNIS_SCRAM_HASH_LEN];
	uint8_t recovered_stored_key[SNIS_SCRAM_HASH_LEN];
	size_t i;
	int match;

	if (!shipname || !verifier || !client_nonce || !server_nonce ||
	    !client_proof || !server_sig || !valid_iterations(verifier->iterations))
		return -1;

	snis_scram_build_auth_message(shipname, client_nonce, server_nonce,
					verifier->salt, verifier->iterations, auth_hash);
	snis_hmac_sha256(verifier->stored_key, sizeof(verifier->stored_key),
			auth_hash, sizeof(auth_hash), client_sig);

	for (i = 0; i < SNIS_SCRAM_HASH_LEN; i++)
		recovered_client_key[i] = (uint8_t) (client_proof[i] ^ client_sig[i]);

	snis_sha256(recovered_client_key, sizeof(recovered_client_key), recovered_stored_key);
	match = snis_scram_consttime_eq(recovered_stored_key,
					verifier->stored_key, SNIS_SCRAM_HASH_LEN);
	if (match)
		snis_hmac_sha256(verifier->server_key, sizeof(verifier->server_key),
				auth_hash, sizeof(auth_hash), server_sig);
	else
		memset(server_sig, 0, SNIS_SCRAM_HASH_LEN);

	snis_scram_memzero(auth_hash, sizeof(auth_hash));
	snis_scram_memzero(client_sig, sizeof(client_sig));
	snis_scram_memzero(recovered_client_key, sizeof(recovered_client_key));
	snis_scram_memzero(recovered_stored_key, sizeof(recovered_stored_key));
	return match ? 0 : -1;
}

void snis_scram_server_signature(const char *shipname,
					const struct snis_scram_verifier *verifier,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					uint8_t server_sig[SNIS_SCRAM_HASH_LEN])
{
	uint8_t auth_hash[SNIS_SCRAM_HASH_LEN];

	snis_scram_build_auth_message(shipname, client_nonce, server_nonce,
					verifier->salt, verifier->iterations, auth_hash);
	snis_hmac_sha256(verifier->server_key, sizeof(verifier->server_key),
			auth_hash, sizeof(auth_hash), server_sig);
	snis_scram_memzero(auth_hash, sizeof(auth_hash));
}

void snis_mv_default_key_path(char *out, size_t out_size)
{
	const char *env;

	if (!out || out_size == 0)
		return;
	env = getenv("SNIS_DB_DIR");
	if (env && env[0] != '\0') {
		snprintf(out, out_size, "%s/%s", env, SNIS_MV_KEY_FILENAME);
		return;
	}
	env = getenv("XDG_DATA_HOME");
	if (env && env[0] == '/') {
		snprintf(out, out_size, "%s/space-nerds-in-space/%s",
			env, SNIS_MV_KEY_FILENAME);
		return;
	}
	env = getenv("HOME");
	if (env && env[0] != '\0') {
		snprintf(out, out_size, "%s/.local/share/space-nerds-in-space/%s",
			env, SNIS_MV_KEY_FILENAME);
		return;
	}
	snprintf(out, out_size, "./%s", SNIS_MV_KEY_FILENAME);
}

int snis_mv_load_key_file(const char *path, uint8_t key[SNIS_MV_KEY_LEN])
{
	struct stat st;
	char buf[256];
	size_t total = 0;
	ssize_t n;
	int fd, rc = -1;

	if (!path || !key)
		return -1;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		return -1;
	}
	if ((st.st_mode & 0077) != 0)
		fprintf(stderr,
			"WARNING: multiverse key file '%s' has permissions %04o; recommend chmod 0600\n",
			path, (unsigned int) (st.st_mode & 0777));

	while (total < sizeof(buf) - 1) {
		n = read(fd, buf + total, sizeof(buf) - 1 - total);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			goto out;
		}
		if (n == 0)
			break;
		total += (size_t) n;
	}
	buf[total] = '\0';
	while (total > 0 &&
	       (buf[total - 1] == '\n' || buf[total - 1] == '\r' ||
		buf[total - 1] == ' ' || buf[total - 1] == '\t')) {
		buf[--total] = '\0';
	}
	if (snis_scram_parse_hex(buf, key, SNIS_MV_KEY_LEN) == 0)
		rc = 0;
out:
	close(fd);
	snis_scram_memzero(buf, sizeof(buf));
	if (rc != 0)
		snis_scram_memzero(key, SNIS_MV_KEY_LEN);
	return rc;
}

int snis_mv_load_or_create_key_file(const char *path, uint8_t key[SNIS_MV_KEY_LEN])
{
	char hex[SNIS_MV_KEY_LEN * 2 + 2];
	size_t off = 0, len;
	ssize_t n;
	int fd;

	if (!path || !key)
		return -1;
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) {
		if (errno == EEXIST)
			return snis_mv_load_key_file(path, key);
		fprintf(stderr, "Cannot create multiverse key file '%s': %s\n",
			path, strerror(errno));
		return -1;
	}
	if (snis_scram_random_bytes(key, SNIS_MV_KEY_LEN) != 0) {
		close(fd);
		unlink(path);
		snis_scram_memzero(key, SNIS_MV_KEY_LEN);
		return -1;
	}
	snis_scram_format_hex(key, SNIS_MV_KEY_LEN, hex, sizeof(hex));
	len = SNIS_MV_KEY_LEN * 2;
	hex[len++] = '\n';
	hex[len] = '\0';
	while (off < len) {
		n = write(fd, hex + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			goto fail;
		}
		off += (size_t) n;
	}
	if (fsync(fd) != 0)
		goto fail;
	close(fd);
	snis_scram_memzero(hex, sizeof(hex));
	fprintf(stderr, "Generated new multiverse key at %s\n", path);
	return 0;

fail:
	close(fd);
	unlink(path);
	snis_scram_memzero(hex, sizeof(hex));
	snis_scram_memzero(key, SNIS_MV_KEY_LEN);
	return -1;
}

void snis_mv_compute_auth_mac(const uint8_t key[SNIS_MV_KEY_LEN],
				const char *role_label,
				const char *starsystem_buf, size_t starsystem_len,
				const uint8_t mv_nonce[SNIS_MV_NONCE_LEN],
				const uint8_t srv_nonce[SNIS_MV_NONCE_LEN],
				uint8_t out_mac[SNIS_MV_MAC_LEN])
{
	struct snis_sha256_ctx ctx;
	uint8_t transcript[SNIS_SCRAM_HASH_LEN];

	snis_sha256_init(&ctx);
	snis_sha256_update(&ctx, (const uint8_t *) "snis-mv-auth-v1:", 16);
	snis_sha256_update(&ctx, (const uint8_t *) role_label, strlen(role_label) + 1);
	if (starsystem_len > 0)
		snis_sha256_update(&ctx, (const uint8_t *) starsystem_buf, starsystem_len);
	snis_sha256_update(&ctx, mv_nonce, SNIS_MV_NONCE_LEN);
	snis_sha256_update(&ctx, srv_nonce, SNIS_MV_NONCE_LEN);
	snis_sha256_final(&ctx, transcript);
	snis_hmac_sha256(key, SNIS_MV_KEY_LEN, transcript, sizeof(transcript), out_mac);
	snis_scram_memzero(transcript, sizeof(transcript));
}

#ifdef TEST_SNIS_SCRAM

static int check_hex(const char *label, const uint8_t *actual, size_t len, const char *expected_hex)
{
	char hex[128];

	if (len * 2 + 1 > sizeof(hex)) {
		fprintf(stderr, "FAIL: %s (buffer too small)\n", label);
		return 1;
	}
	snis_scram_format_hex(actual, len, hex, sizeof(hex));
	if (strcmp(hex, expected_hex) != 0) {
		fprintf(stderr, "FAIL: %s\n  got:      %s\n  expected: %s\n",
			label, hex, expected_hex);
		return 1;
	}
	return 0;
}

static int test_sha256_vectors(void)
{
	static const char msg3[] =
		"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	uint8_t digest[SNIS_SCRAM_HASH_LEN];
	int fail = 0;

	snis_sha256((const uint8_t *) "", 0, digest);
	fail |= check_hex("sha256 empty", digest, sizeof(digest),
		"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

	snis_sha256((const uint8_t *) "abc", 3, digest);
	fail |= check_hex("sha256 abc", digest, sizeof(digest),
		"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

	snis_sha256((const uint8_t *) msg3, strlen(msg3), digest);
	fail |= check_hex("sha256 448-bit", digest, sizeof(digest),
		"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

	return fail;
}

static int test_hmac_vectors(void)
{
	uint8_t key1[20];
	uint8_t key6[131];
	uint8_t mac[SNIS_SCRAM_HASH_LEN];
	int fail = 0;

	memset(key1, 0x0b, sizeof(key1));
	snis_hmac_sha256(key1, sizeof(key1),
			(const uint8_t *) "Hi There", 8, mac);
	fail |= check_hex("hmac rfc4231 case 1", mac, sizeof(mac),
		"b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

	snis_hmac_sha256((const uint8_t *) "Jefe", 4,
			(const uint8_t *) "what do ya want for nothing?", 28, mac);
	fail |= check_hex("hmac rfc4231 case 2", mac, sizeof(mac),
		"5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

	memset(key6, 0xaa, sizeof(key6));
	snis_hmac_sha256(key6, sizeof(key6),
			(const uint8_t *) "Test Using Larger Than Block-Size Key - Hash Key First",
			54, mac);
	fail |= check_hex("hmac rfc4231 case 6", mac, sizeof(mac),
		"60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

	return fail;
}

static int test_pbkdf2_vectors(void)
{
	static const char pw4[] = "passwordPASSWORDpassword";
	static const char salt4[] = "saltSALTsaltSALTsaltSALTsaltSALTsalt";
	uint8_t dk32[32];
	uint8_t dk40[40];
	int fail = 0;

	if (snis_pbkdf2_hmac_sha256((const uint8_t *) "password", 8,
					(const uint8_t *) "salt", 4, 1,
					dk32, sizeof(dk32)) != 0)
		return 1;
	fail |= check_hex("pbkdf2 c=1", dk32, sizeof(dk32),
		"120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");

	if (snis_pbkdf2_hmac_sha256((const uint8_t *) "password", 8,
					(const uint8_t *) "salt", 4, 2,
					dk32, sizeof(dk32)) != 0)
		return 1;
	fail |= check_hex("pbkdf2 c=2", dk32, sizeof(dk32),
		"ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");

	if (snis_pbkdf2_hmac_sha256((const uint8_t *) "password", 8,
					(const uint8_t *) "salt", 4, 4096,
					dk32, sizeof(dk32)) != 0)
		return 1;
	fail |= check_hex("pbkdf2 c=4096", dk32, sizeof(dk32),
		"c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");

	if (snis_pbkdf2_hmac_sha256((const uint8_t *) pw4, strlen(pw4),
					(const uint8_t *) salt4, strlen(salt4), 4096,
					dk40, sizeof(dk40)) != 0)
		return 1;
	fail |= check_hex("pbkdf2 dkLen=40 c=4096", dk40, sizeof(dk40),
		"348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1c635518c7dac47e9");

	if (snis_pbkdf2_hmac_sha256((const uint8_t *) "password", 8,
					(const uint8_t *) "salt", 4, 0,
					dk32, sizeof(dk32)) == 0) {
		fprintf(stderr, "FAIL: pbkdf2 accepted iterations=0\n");
		fail = 1;
	}
	if (snis_pbkdf2_hmac_sha256((const uint8_t *) "password", 8,
					(const uint8_t *) "salt", 4, 1,
					dk32, 0) == 0) {
		fprintf(stderr, "FAIL: pbkdf2 accepted out_len=0\n");
		fail = 1;
	}

	return fail;
}

static int test_scram_roundtrip(void)
{
	struct snis_scram_verifier v;
	uint8_t salt[SNIS_SCRAM_SALT_LEN];
	uint8_t cnonce[SNIS_SCRAM_NONCE_LEN];
	uint8_t snonce[SNIS_SCRAM_NONCE_LEN];
	uint8_t other_nonce[SNIS_SCRAM_NONCE_LEN];
	uint8_t proof[SNIS_SCRAM_HASH_LEN];
	uint8_t tampered_proof[SNIS_SCRAM_HASH_LEN];
	uint8_t expected_ssig[SNIS_SCRAM_HASH_LEN];
	uint8_t actual_ssig[SNIS_SCRAM_HASH_LEN];
	uint8_t key1[SNIS_SCRAM_SHIP_KEY_LEN];
	uint8_t key2[SNIS_SCRAM_SHIP_KEY_LEN];
	uint8_t key3[SNIS_SCRAM_SHIP_KEY_LEN];
	uint8_t rand1[32], rand2[32];
	uint8_t parsed[16];
	char hex[33];
	const uint32_t iters = SNIS_SCRAM_MIN_ITERATIONS;
	int fail = 0;

	/* Ship key determinism and distinctness */
	snis_scram_ship_key("enterprise", key1);
	snis_scram_ship_key("enterprise", key2);
	snis_scram_ship_key("voyager", key3);
	if (memcmp(key1, key2, sizeof(key1)) != 0 ||
	    memcmp(key1, key3, sizeof(key1)) == 0) {
		fprintf(stderr, "FAIL: ship_key determinism/distinctness\n");
		fail = 1;
	}

	/* Random bytes */
	if (snis_scram_random_bytes(rand1, sizeof(rand1)) != 0 ||
	    snis_scram_random_bytes(rand2, sizeof(rand2)) != 0 ||
	    memcmp(rand1, rand2, sizeof(rand1)) == 0) {
		fprintf(stderr, "FAIL: random_bytes\n");
		fail = 1;
	}

	/* Hex format/parse round-trip and invalid inputs */
	memcpy(salt, rand1, sizeof(salt));
	snis_scram_format_hex(salt, sizeof(salt), hex, sizeof(hex));
	if (snis_scram_parse_hex(hex, parsed, sizeof(parsed)) != 0 ||
	    memcmp(salt, parsed, sizeof(salt)) != 0) {
		fprintf(stderr, "FAIL: hex round-trip\n");
		fail = 1;
	}
	if (snis_scram_parse_hex("001122", parsed, sizeof(parsed)) == 0 ||
	    snis_scram_parse_hex("zz000000000000000000000000000000", parsed, sizeof(parsed)) == 0) {
		fprintf(stderr, "FAIL: parse_hex accepted invalid input\n");
		fail = 1;
	}

	/* Out-of-range iterations */
	if (snis_scram_derive_verifier("khaaan", salt, 0, &v) == 0 ||
	    snis_scram_derive_verifier("khaaan", salt, 100, &v) == 0 ||
	    snis_scram_derive_verifier("khaaan", salt, SNIS_SCRAM_MAX_ITERATIONS + 1, &v) == 0) {
		fprintf(stderr, "FAIL: derive_verifier accepted out-of-range iterations\n");
		fail = 1;
	}

	if (snis_scram_derive_verifier("khaaan", salt, iters, &v) != 0) {
		fprintf(stderr, "FAIL: derive_verifier failed\n");
		return 1;
	}

	if (snis_scram_random_bytes(cnonce, sizeof(cnonce)) != 0 ||
	    snis_scram_random_bytes(snonce, sizeof(snonce)) != 0 ||
	    snis_scram_random_bytes(other_nonce, sizeof(other_nonce)) != 0)
		return 1;

	/* Valid login round-trip */
	if (snis_scram_client_proof("enterprise", "khaaan", cnonce, snonce,
					salt, iters, proof, expected_ssig) != 0) {
		fprintf(stderr, "FAIL: client_proof failed\n");
		return 1;
	}
	if (snis_scram_verify_client_proof("enterprise", &v, cnonce, snonce,
						proof, actual_ssig) != 0) {
		fprintf(stderr, "FAIL: valid proof rejected\n");
		fail = 1;
	}
	if (!snis_scram_consttime_eq(expected_ssig, actual_ssig, sizeof(actual_ssig))) {
		fprintf(stderr, "FAIL: server signature mismatch\n");
		fail = 1;
	}

	/* Server signature helper matches */
	snis_scram_server_signature("enterprise", &v, cnonce, snonce, actual_ssig);
	if (!snis_scram_consttime_eq(expected_ssig, actual_ssig, sizeof(actual_ssig))) {
		fprintf(stderr, "FAIL: server_signature helper mismatch\n");
		fail = 1;
	}

	/* Wrong password rejected */
	if (snis_scram_client_proof("enterprise", "spock", cnonce, snonce,
					salt, iters, tampered_proof, expected_ssig) != 0)
		return 1;
	if (snis_scram_verify_client_proof("enterprise", &v, cnonce, snonce,
						tampered_proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: wrong password accepted\n");
		fail = 1;
	}

	/* Wrong shipname rejected */
	if (snis_scram_verify_client_proof("voyager", &v, cnonce, snonce,
						proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: wrong shipname accepted\n");
		fail = 1;
	}

	/* Replayed proof with different server_nonce rejected */
	if (snis_scram_verify_client_proof("enterprise", &v, cnonce, other_nonce,
						proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: replayed proof with different server_nonce accepted\n");
		fail = 1;
	}

	/* Tampered client_nonce rejected */
	memcpy(other_nonce, cnonce, sizeof(other_nonce));
	other_nonce[0] ^= 0x01;
	if (snis_scram_verify_client_proof("enterprise", &v, other_nonce, snonce,
						proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: tampered client_nonce accepted\n");
		fail = 1;
	}

	/* Tampered salt rejected */
	struct snis_scram_verifier v_bad = v;

	v_bad.salt[0] ^= 0x01;
	if (snis_scram_verify_client_proof("enterprise", &v_bad, cnonce, snonce,
						proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: tampered salt accepted\n");
		fail = 1;
	}

	/* Tampered client_proof rejected */
	memcpy(tampered_proof, proof, sizeof(tampered_proof));
	tampered_proof[5] ^= 0x80;
	if (snis_scram_verify_client_proof("enterprise", &v, cnonce, snonce,
						tampered_proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: tampered client_proof accepted\n");
		fail = 1;
	}

	/* Out-of-range iterations rejected by client_proof / verify */
	if (snis_scram_client_proof("enterprise", "khaaan", cnonce, snonce,
					salt, 100, proof, expected_ssig) == 0) {
		fprintf(stderr, "FAIL: client_proof accepted out-of-range iterations\n");
		fail = 1;
	}
	v_bad = v;
	v_bad.iterations = 100;
	if (snis_scram_verify_client_proof("enterprise", &v_bad, cnonce, snonce,
						proof, actual_ssig) == 0) {
		fprintf(stderr, "FAIL: verify accepted out-of-range iterations\n");
		fail = 1;
	}

	return fail;
}

static int test_mv_key_and_mac(void)
{
	char dir_tmpl[] = "/tmp/test_mv_key_XXXXXX";
	char key_path[128];
	char bad_path[128];
	char sys1[20], sys2[20];
	uint8_t k1[SNIS_MV_KEY_LEN], k2[SNIS_MV_KEY_LEN], k3[SNIS_MV_KEY_LEN];
	uint8_t n1[SNIS_MV_NONCE_LEN], n2[SNIS_MV_NONCE_LEN];
	uint8_t m_srv[SNIS_MV_MAC_LEN], m_srv2[SNIS_MV_MAC_LEN];
	uint8_t m_mv[SNIS_MV_MAC_LEN], m_other[SNIS_MV_MAC_LEN];
	struct stat st;
	int fd, fail = 0;

	if (!mkdtemp(dir_tmpl)) {
		fprintf(stderr, "FAIL: mkdtemp failed\n");
		return 1;
	}
	snprintf(key_path, sizeof(key_path), "%s/multiverse.key", dir_tmpl);
	snprintf(bad_path, sizeof(bad_path), "%s/bad.key", dir_tmpl);

	if (snis_mv_load_key_file(key_path, k1) == 0) {
		fprintf(stderr, "FAIL: load_key_file succeeded on missing file\n");
		fail = 1;
	}
	if (snis_mv_load_or_create_key_file(key_path, k1) != 0) {
		fprintf(stderr, "FAIL: load_or_create failed to create key\n");
		fail = 1;
		goto out;
	}
	if (stat(key_path, &st) != 0 || (st.st_mode & 0777) != 0600) {
		fprintf(stderr, "FAIL: created key file mode is %04o, expected 0600\n",
			(unsigned int) (st.st_mode & 0777));
		fail = 1;
	}
	if (snis_mv_load_or_create_key_file(key_path, k2) != 0 ||
	    !snis_scram_consttime_eq(k1, k2, sizeof(k1))) {
		fprintf(stderr, "FAIL: second load_or_create did not return same key\n");
		fail = 1;
	}
	fd = open(bad_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd >= 0) {
		static const char bad[] = "0123abcd\n";
		ssize_t nw = write(fd, bad, sizeof(bad) - 1);

		close(fd);
		if (nw != (ssize_t) (sizeof(bad) - 1)) {
			fprintf(stderr, "FAIL: short write to bad key file\n");
			fail = 1;
		}
		if (snis_mv_load_key_file(bad_path, k3) == 0) {
			fprintf(stderr, "FAIL: load_key_file accepted short hex key\n");
			fail = 1;
		}
		unlink(bad_path);
	} else {
		fail = 1;
	}

	memset(sys1, 0, sizeof(sys1));
	memset(sys2, 0, sizeof(sys2));
	snprintf(sys1, sizeof(sys1), "default");
	snprintf(sys2, sizeof(sys2), "karado");
	memset(n1, 0x11, sizeof(n1));
	memset(n2, 0x22, sizeof(n2));
	memset(k3, 0x33, sizeof(k3));

	snis_mv_compute_auth_mac(k1, "server", sys1, sizeof(sys1), n1, n2, m_srv);
	snis_mv_compute_auth_mac(k1, "server", sys1, sizeof(sys1), n1, n2, m_srv2);
	snis_mv_compute_auth_mac(k1, "multiverse", sys1, sizeof(sys1), n1, n2, m_mv);
	if (!snis_scram_consttime_eq(m_srv, m_srv2, sizeof(m_srv))) {
		fprintf(stderr, "FAIL: mv_compute_auth_mac not deterministic\n");
		fail = 1;
	}
	if (snis_scram_consttime_eq(m_srv, m_mv, sizeof(m_srv))) {
		fprintf(stderr, "FAIL: mv_compute_auth_mac lacks role separation\n");
		fail = 1;
	}
	snis_mv_compute_auth_mac(k1, "server", sys2, sizeof(sys2), n1, n2, m_other);
	if (snis_scram_consttime_eq(m_srv, m_other, sizeof(m_srv))) {
		fprintf(stderr, "FAIL: mv_compute_auth_mac ignores starsystem\n");
		fail = 1;
	}
	snis_mv_compute_auth_mac(k3, "server", sys1, sizeof(sys1), n1, n2, m_other);
	if (snis_scram_consttime_eq(m_srv, m_other, sizeof(m_srv))) {
		fprintf(stderr, "FAIL: mv_compute_auth_mac ignores key\n");
		fail = 1;
	}
	n2[0] ^= 0x01;
	snis_mv_compute_auth_mac(k1, "server", sys1, sizeof(sys1), n1, n2, m_other);
	if (snis_scram_consttime_eq(m_srv, m_other, sizeof(m_srv))) {
		fprintf(stderr, "FAIL: mv_compute_auth_mac ignores nonce\n");
		fail = 1;
	}

out:
	unlink(key_path);
	rmdir(dir_tmpl);
	return fail;
}

int main(void)
{
	int fail = 0;

	fail |= test_sha256_vectors();
	fail |= test_hmac_vectors();
	fail |= test_pbkdf2_vectors();
	fail |= test_scram_roundtrip();
	fail |= test_mv_key_and_mac();

	if (fail) {
		fprintf(stderr, "test-scram: FAIL\n");
		return 1;
	}
	printf("test-scram: PASS\n");
	return 0;
}

#endif
