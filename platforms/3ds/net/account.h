/* A sign-in remembered on the SD card, sealed to this console (account.c). */
#pragma once

#include <stddef.h>

/* 1 when saved; 0 when this console gives no key, or the write failed */
int account_save(const char *path, const char *user, const char *password);
/* 1 with the name and the password; 0 when none, or not this console's */
int account_load(const char *path, char *user, size_t usern, char *password,
		 size_t passn);
