#ifndef SNIS_SCRAM_H__
#define SNIS_SCRAM_H__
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

/*
 * Self-contained SHA-256, HMAC-SHA-256, PBKDF2-HMAC-SHA-256, and
 * SCRAM-SHA-256 challenge-response mutual authentication, with no external
 * cryptography library dependencies.
 *
 * Security model:
 * Plaintext passwords are never sent over the network or stored on the server.
 * Instead, the server persists only a struct snis_scram_verifier containing
 * salt, iterations, stored_key, and server_key.  Both sides authenticate each
 * other: client_proof proves the client knows the password, and server_sig
 * proves the server holds the matching server_key.
 *
 * Registration flow (new ship):
 * 1. Client generates client_nonce with snis_scram_random_bytes() and sends
 *    shipname and client_nonce to the server.
 * 2. Server generates salt and server_nonce with snis_scram_random_bytes(),
 *    chooses iterations (e.g. SNIS_SCRAM_DEFAULT_ITERATIONS), and sends them
 *    to the client.
 * 3. Client calls snis_scram_derive_verifier() to compute stored_key and
 *    server_key, calls snis_scram_server_signature() to compute
 *    expected_server_sig, sends stored_key and server_key to the server, and
 *    scrubs its temporary verifier with snis_scram_memzero().
 * 4. Server stores the struct snis_scram_verifier, computes server_sig with
 *    snis_scram_server_signature(), and returns it to the client.
 * 5. Client checks snis_scram_consttime_eq(server_sig, expected_server_sig,
 *    SNIS_SCRAM_HASH_LEN).
 *
 * Login flow (existing ship):
 * 1. Client generates a fresh client_nonce and sends shipname and
 *    client_nonce to the server.
 * 2. Server looks up the ship's struct snis_scram_verifier (for example,
 *    keyed by snis_scram_ship_key()), generates a fresh server_nonce, and
 *    sends verifier.salt, verifier.iterations, and server_nonce.
 * 3. Client calls snis_scram_client_proof() to produce client_proof and
 *    expected_server_sig, and sends client_proof to the server.
 * 4. Server calls snis_scram_verify_client_proof() to check client_proof and
 *    compute server_sig, returning server_sig on success.
 * 5. Client verifies server_sig against expected_server_sig using
 *    snis_scram_consttime_eq().
 *
 * Usage notes:
 * - Always generate fresh nonces for every handshake.
 * - Always compare proofs, signatures, and keys with
 *   snis_scram_consttime_eq(), not memcmp().
 * - Scrub temporary secrets (passwords, verifiers, proofs, signatures) with
 *   snis_scram_memzero() when done.
 * - Use snis_scram_format_hex() and snis_scram_parse_hex() when persisting
 *   binary fields in text files.
 *
 * Example (registration followed by one login handshake):
 *
 * #include <stdio.h>
 * #include "snis_scram.h"
 *
 * int main(void)
 * {
 *	const char *ship = "enterprise";
 *	const char *pw = "correct horse battery staple";
 *	const uint32_t iters = SNIS_SCRAM_DEFAULT_ITERATIONS;
 *	struct snis_scram_verifier verifier;
 *	uint8_t salt[SNIS_SCRAM_SALT_LEN];
 *	uint8_t cnonce[SNIS_SCRAM_NONCE_LEN];
 *	uint8_t snonce[SNIS_SCRAM_NONCE_LEN];
 *	uint8_t proof[SNIS_SCRAM_HASH_LEN];
 *	uint8_t expected_sig[SNIS_SCRAM_HASH_LEN];
 *	uint8_t server_sig[SNIS_SCRAM_HASH_LEN];
 *	int ok;
 *
 *	if (snis_scram_random_bytes(salt, sizeof(salt)) != 0 ||
 *	    snis_scram_derive_verifier(pw, salt, iters, &verifier) != 0)
 *		return 1;
 *
 *	if (snis_scram_random_bytes(cnonce, sizeof(cnonce)) != 0 ||
 *	    snis_scram_random_bytes(snonce, sizeof(snonce)) != 0)
 *		return 1;
 *
 *	if (snis_scram_client_proof(ship, pw, cnonce, snonce,
 *				    verifier.salt, verifier.iterations,
 *				    proof, expected_sig) != 0)
 *		return 1;
 *
 *	if (snis_scram_verify_client_proof(ship, &verifier, cnonce, snonce,
 *					   proof, server_sig) != 0)
 *		return 1;
 *
 *	ok = snis_scram_consttime_eq(server_sig, expected_sig,
 *				     SNIS_SCRAM_HASH_LEN);
 *	printf("mutual auth: %s\n", ok ? "ok" : "failed");
 *
 *	snis_scram_memzero(&verifier, sizeof(verifier));
 *	snis_scram_memzero(proof, sizeof(proof));
 *	snis_scram_memzero(expected_sig, sizeof(expected_sig));
 *	snis_scram_memzero(server_sig, sizeof(server_sig));
 *	return ok ? 0 : 1;
 * }
 */

#include <stddef.h>
#include <stdint.h>

/* Byte lengths for digests, keys, salts, and nonces. */
#define SNIS_SCRAM_HASH_LEN 32
#define SNIS_SCRAM_SALT_LEN 16
#define SNIS_SCRAM_NONCE_LEN 24
#define SNIS_SCRAM_SHIP_KEY_LEN 32

/* Accepted PBKDF2-HMAC-SHA-256 iteration count bounds for SCRAM helpers. */
#define SNIS_SCRAM_DEFAULT_ITERATIONS 100000U
#define SNIS_SCRAM_MIN_ITERATIONS 4096U
#define SNIS_SCRAM_MAX_ITERATIONS 2000000U

/*
 * Server-side persistent credential for a single ship; never holds the
 * plaintext password.  stored_key is SHA256(ClientKey) and server_key is
 * HMAC-SHA-256(SaltedPassword, "Server Key").
 */
struct snis_scram_verifier {
	uint8_t salt[SNIS_SCRAM_SALT_LEN];
	uint32_t iterations;
	uint8_t stored_key[SNIS_SCRAM_HASH_LEN];
	uint8_t server_key[SNIS_SCRAM_HASH_LEN];
};

/*
 * Streaming state for snis_sha256_init(), snis_sha256_update(), and
 * snis_sha256_final().  Treat as opaque; snis_sha256_final() zeroes it.
 */
struct snis_sha256_ctx {
	uint32_t state[8];
	uint64_t bitcount;
	uint8_t buffer[64];
	size_t buffer_len;
};

/* Initialize a streaming SHA-256 context for a new digest calculation. */
void snis_sha256_init(struct snis_sha256_ctx *ctx);

/*
 * Feed len bytes from data into the running SHA-256 context.
 * May be called zero or more times before snis_sha256_final();
 * len == 0 is a no-op.
 */
void snis_sha256_update(struct snis_sha256_ctx *ctx, const uint8_t *data, size_t len);

/*
 * Finalize the SHA-256 computation, write the 32-byte digest to out,
 * and wipe ctx with snis_scram_memzero().
 */
void snis_sha256_final(struct snis_sha256_ctx *ctx, uint8_t out[SNIS_SCRAM_HASH_LEN]);

/* Compute SHA-256 over data[0..len-1] in one call and write the digest to out. */
void snis_sha256(const uint8_t *data, size_t len, uint8_t out[SNIS_SCRAM_HASH_LEN]);

/*
 * Compute RFC 2104 HMAC-SHA-256 over data using key, write the 32-byte MAC
 * to out, and wipe intermediate key material before returning.
 */
void snis_hmac_sha256(const uint8_t *key, size_t key_len,
			const uint8_t *data, size_t data_len,
			uint8_t out[SNIS_SCRAM_HASH_LEN]);

/*
 * Derive out_len bytes into out using PBKDF2-HMAC-SHA-256.
 * Unlike the higher-level SCRAM helpers, this primitive accepts any
 * iterations >= 1.  Intermediate key material is wiped before returning.
 * Returns 0 on success, or -1 on invalid arguments (iterations == 0,
 * out_len == 0, NULL out, or NULL password/salt with non-zero length).
 */
int snis_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
				const uint8_t *salt, size_t salt_len,
				uint32_t iterations, uint8_t *out, size_t out_len);

/*
 * Fill buf with len cryptographically strong random bytes read from
 * /dev/urandom, for generating salts and nonces.
 * Returns 0 on success (len == 0 succeeds), or -1 on failure.
 */
int snis_scram_random_bytes(uint8_t *buf, size_t len);

/*
 * Compare a[0..len-1] and b[0..len-1] in constant time to avoid timing leaks.
 * Always use this instead of memcmp() for proofs, signatures, and keys.
 * Returns 1 if equal, 0 if different.
 */
int snis_scram_consttime_eq(const uint8_t *a, const uint8_t *b, size_t len);

/*
 * Overwrite len bytes at buf with zeros through a volatile pointer so the
 * compiler cannot optimize the clear away.  Use to scrub passwords,
 * verifiers, proofs, and signatures before freeing or leaving scope.
 */
void snis_scram_memzero(void *buf, size_t len);

/*
 * Format in[0..in_len-1] as a NUL-terminated lowercase hex string in out.
 * out_size should be at least in_len * 2 + 1; if smaller, output is truncated
 * to whole input bytes and NUL-terminated.  No-op if !out || out_size == 0.
 * Useful for storing verifiers and ship keys in text files.
 */
void snis_scram_format_hex(const uint8_t *in, size_t in_len, char *out, size_t out_size);

/*
 * Parse an exact-length hex string (case-insensitive; strlen(hex) must equal
 * out_len * 2) into out[0..out_len-1].
 * Returns 0 on success, or -1 on NULL pointers, wrong length, or invalid hex.
 */
int snis_scram_parse_hex(const char *hex, uint8_t *out, size_t out_len);

/*
 * Compute the deterministic 32-byte lookup key SHA256("snis-ship-v1:" ||
 * shipname) for indexing ships without using raw ship names as storage keys.
 * shipname must be a non-NULL NUL-terminated string.
 */
void snis_scram_ship_key(const char *shipname, uint8_t ship_key[SNIS_SCRAM_SHIP_KEY_LEN]);

/*
 * Derive a struct snis_scram_verifier (salt, iterations, stored_key,
 * server_key) from a NUL-terminated password, 16-byte salt, and iterations
 * (must be in [SNIS_SCRAM_MIN_ITERATIONS, SNIS_SCRAM_MAX_ITERATIONS]).
 * Used during registration; callers on the client should wipe temporary
 * verifiers with snis_scram_memzero() once the keys are sent.
 * Returns 0 on success, or -1 on invalid arguments or derivation error.
 */
int snis_scram_derive_verifier(const char *password,
				const uint8_t salt[SNIS_SCRAM_SALT_LEN],
				uint32_t iterations,
				struct snis_scram_verifier *out);

/*
 * Compute the 32-byte transcript hash auth_hash binding "snis-scram-v1:",
 * big-endian 16-bit shipname length, shipname, client_nonce, server_nonce,
 * salt, and big-endian 32-bit iterations.  Called internally by the proof
 * and signature helpers and exposed for testing or diagnostics.
 */
void snis_scram_build_auth_message(const char *shipname,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t salt[SNIS_SCRAM_SALT_LEN],
					uint32_t iterations,
					uint8_t auth_hash[SNIS_SCRAM_HASH_LEN]);

/*
 * Client-side login helper.  From shipname, plaintext password, both nonces,
 * and the server's salt and iterations, writes client_proof (sent to the
 * server) and expected_server_sig (compared against the server's reply with
 * snis_scram_consttime_eq()).  Rejects iterations outside
 * [SNIS_SCRAM_MIN_ITERATIONS, SNIS_SCRAM_MAX_ITERATIONS] and wipes all
 * intermediate secrets.  Returns 0 on success, or -1 on error.
 */
int snis_scram_client_proof(const char *shipname, const char *password,
				const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
				const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
				const uint8_t salt[SNIS_SCRAM_SALT_LEN],
				uint32_t iterations,
				uint8_t client_proof[SNIS_SCRAM_HASH_LEN],
				uint8_t expected_server_sig[SNIS_SCRAM_HASH_LEN]);

/*
 * Server-side login verifier.  Recomputes auth_hash, recovers ClientKey from
 * client_proof, checks SHA256(ClientKey) == verifier->stored_key in constant
 * time, and on success writes server_sig for mutual authentication and
 * returns 0.  On mismatch or invalid arguments (including verifier->iterations
 * outside [SNIS_SCRAM_MIN_ITERATIONS, SNIS_SCRAM_MAX_ITERATIONS]), zeroes
 * server_sig and returns -1.
 */
int snis_scram_verify_client_proof(const char *shipname,
					const struct snis_scram_verifier *verifier,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t client_proof[SNIS_SCRAM_HASH_LEN],
					uint8_t server_sig[SNIS_SCRAM_HASH_LEN]);

/*
 * Compute server_sig = HMAC-SHA-256(verifier->server_key, auth_hash) directly
 * from verifier and the handshake nonces.  Used during registration, where
 * there is no client_proof to verify, so both client and server can compute
 * the server signature and confirm agreement on the newly registered
 * server_key.
 */
void snis_scram_server_signature(const char *shipname,
					const struct snis_scram_verifier *verifier,
					const uint8_t client_nonce[SNIS_SCRAM_NONCE_LEN],
					const uint8_t server_nonce[SNIS_SCRAM_NONCE_LEN],
					uint8_t server_sig[SNIS_SCRAM_HASH_LEN]);

/* Shared-key mutual HMAC-SHA-256 authentication for snis_server <-> snis_multiverse. */
#define SNIS_MV_KEY_LEN 32
#define SNIS_MV_NONCE_LEN SNIS_SCRAM_NONCE_LEN
#define SNIS_MV_MAC_LEN SNIS_SCRAM_HASH_LEN
#define SNIS_MV_KEY_FILENAME "multiverse.key"

/*
 * Resolve the default multiverse.key path into out:
 * $SNIS_DB_DIR/multiverse.key, else $XDG_DATA_HOME/space-nerds-in-space/multiverse.key,
 * else $HOME/.local/share/space-nerds-in-space/multiverse.key, else ./multiverse.key.
 */
void snis_mv_default_key_path(char *out, size_t out_size);

/*
 * Load a 64-hex-character shared key from path into key.
 * Logs a warning if group/other permissions are set on the file.
 * Returns 0 on success, or -1 on error (scrubbing key on failure).
 */
int snis_mv_load_key_file(const char *path, uint8_t key[SNIS_MV_KEY_LEN]);

/*
 * Load an existing multiverse key file at path, or atomically create a new
 * random key file with mode 0600 if it does not yet exist.
 * Returns 0 on success, or -1 on error (scrubbing key on failure).
 */
int snis_mv_load_or_create_key_file(const char *path, uint8_t key[SNIS_MV_KEY_LEN]);

/*
 * Compute an HMAC-SHA-256 authentication tag over the domain-separated
 * transcript SHA-256("snis-mv-auth-v1:" || role_label || '\0' ||
 * starsystem_buf[0..starsystem_len-1] || mv_nonce || srv_nonce).
 */
void snis_mv_compute_auth_mac(const uint8_t key[SNIS_MV_KEY_LEN],
				const char *role_label,
				const char *starsystem_buf, size_t starsystem_len,
				const uint8_t mv_nonce[SNIS_MV_NONCE_LEN],
				const uint8_t srv_nonce[SNIS_MV_NONCE_LEN],
				uint8_t out_mac[SNIS_MV_MAC_LEN]);

#endif
