/*
 * A sign-in remembered on the SD card, sealed to this console.
 *
 * The key is SHA-256 of a label and the console's unique hash
 * (CFGU_GenHashConsoleUnique): 64 bits from the console's own ID, which
 * no file on the SD card holds. The name and the password are sealed
 * with AES-256-GCM under it, a fresh nonce each time. A copy of the file
 * opens on no other console, and a changed byte does not open at all.
 * The friend code seed would do on a console, but Azahar gives a new
 * one each boot, so nothing sealed there opened again; its console ID
 * is kept.
 *
 * The file: "XIAC0001", the nonce (12 bytes), the sealed name and password
 * (each NUL-ended, in 256 bytes), the tag (16 bytes). When nothing can be
 * sealed (no seed, the crypto failed), the user asked that it be kept all
 * the same, unsealed: "XIAP0001" and the name and password as they are.
 */
#include <stdio.h>
#include <string.h>

#include <3ds.h>
#include <psa/crypto.h>

#include "account.h"

#define MAGIC "XIAC0001"
#define PLAIN "XIAP0001"
#define NONCE 12
#define TAG 16
#define SECRET 256
#define LABEL "xi-on-anything 3DS sign-in"
#define SALT 0x58494143 /* "XIAC", for the console's unique hash */

/* the console's unique hash: 0 when the config service gives none */
static u64 console_hash(void)
{
	u64 hash = 0;

	if (R_FAILED(cfguInit()))
		return 0;
	if (R_FAILED(CFGU_GenHashConsoleUnique(SALT, &hash)))
		hash = 0;
	cfguExit();
	return hash;
}

static int console_key(psa_key_id_t *key)
{
	psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
	uint8_t in[sizeof(LABEL) + 8], hash[32];
	size_t hn = 0;
	u64 seed = 0;
	int ok;

	if (psa_crypto_init() != PSA_SUCCESS)
		return 0;
	seed = console_hash();
	if (!seed)
		return 0;
	memcpy(in, LABEL, sizeof(LABEL));
	memcpy(in + sizeof(LABEL), &seed, 8);
	ok = psa_hash_compute(PSA_ALG_SHA_256, in, sizeof(in), hash,
			      sizeof(hash), &hn) == PSA_SUCCESS;
	memset(in, 0, sizeof(in));
	seed = 0;
	psa_set_key_type(&a, PSA_KEY_TYPE_AES);
	psa_set_key_bits(&a, 256);
	psa_set_key_usage_flags(&a,
				PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
	psa_set_key_algorithm(&a, PSA_ALG_GCM);
	ok = ok && psa_import_key(&a, hash, sizeof(hash), key) == PSA_SUCCESS;
	memset(hash, 0, sizeof(hash));
	return ok;
}

/* the name and the password unsealed, when they cannot be sealed */
static int save_plain(const char *path, const uint8_t *secret)
{
	FILE *f = fopen(path, "wb");
	int ok;

	if (!f)
		return 0;
	ok = fwrite(PLAIN, 1, 8, f) == 8 &&
	     fwrite(secret, 1, SECRET, f) == SECRET;
	return fclose(f) == 0 && ok;
}

int account_save(const char *path, const char *user, const char *password)
{
	uint8_t secret[SECRET], out[8 + NONCE + SECRET + TAG];
	size_t un = strlen(user), pn = strlen(password), n = 0;
	psa_key_id_t key;
	FILE *f;
	int ok;

	if (un + pn + 2 > SECRET)
		return 0;
	memset(secret, 0, sizeof(secret));
	memcpy(secret, user, un);
	memcpy(secret + un + 1, password, pn);
	if (!console_key(&key)) {
		ok = save_plain(path, secret);
		memset(secret, 0, sizeof(secret));
		return ok;
	}
	memcpy(out, MAGIC, 8);
	ok = R_SUCCEEDED(PS_GenerateRandomBytes(out + 8, NONCE)) &&
	     psa_aead_encrypt(key, PSA_ALG_GCM, out + 8, NONCE,
			      (const uint8_t *)MAGIC, 8, secret, SECRET,
			      out + 8 + NONCE, SECRET + TAG,
			      &n) == PSA_SUCCESS &&
	     n == SECRET + TAG;
	psa_destroy_key(key);
	if (!ok) {
		ok = save_plain(path, secret);
		memset(secret, 0, sizeof(secret));
		return ok;
	}
	memset(secret, 0, sizeof(secret));
	f = fopen(path, "wb");
	if (!f)
		return 0;
	ok = fwrite(out, 1, sizeof(out), f) == sizeof(out);
	return fclose(f) == 0 && ok;
}

int account_load(const char *path, char *user, size_t usern, char *password,
		 size_t passn)
{
	uint8_t in[8 + NONCE + SECRET + TAG], secret[SECRET];
	size_t n = 0, un;
	psa_key_id_t key;
	FILE *f = fopen(path, "rb");
	int ok;

	if (!f)
		return 0;
	n = fread(in, 1, sizeof(in), f);
	fclose(f);
	if (n >= 8 + SECRET && !memcmp(in, PLAIN, 8)) {
		memcpy(secret, in + 8, SECRET);
		ok = 1;
		goto split;
	}
	if (n != sizeof(in) || memcmp(in, MAGIC, 8) || !console_key(&key))
		return 0;
	n = 0;
	ok = psa_aead_decrypt(key, PSA_ALG_GCM, in + 8, NONCE,
			      (const uint8_t *)MAGIC, 8, in + 8 + NONCE,
			      SECRET + TAG, secret, sizeof(secret),
			      &n) == PSA_SUCCESS &&
	     n == SECRET;
	psa_destroy_key(key);
split:
	un = ok ? strnlen((char *)secret, SECRET - 1) : 0;
	if (ok && un < usern &&
	    strnlen((char *)secret + un + 1, SECRET - un - 1) < passn) {
		snprintf(user, usern, "%s", (char *)secret);
		snprintf(password, passn, "%s", (char *)secret + un + 1);
	} else {
		ok = 0;
	}
	memset(secret, 0, sizeof(secret));
	return ok;
}
