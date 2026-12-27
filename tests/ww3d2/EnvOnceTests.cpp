// Environment overrides read once (rhi_env_once.h): the value at the first read is kept, later changes are not seen.

#include "rhi_env_once.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

static void Set_Env(const char *name, const char *value)
{
#ifdef _WIN32
	_putenv_s(name, value != nullptr ? value : "");
#else
	if (value != nullptr) {
		setenv(name, value, 1);
	} else {
		unsetenv(name);
	}
#endif
}

int main()
{
	// A set variable: its value, also after the environment changes.
	Set_Env("RR_ENV_ONCE_TEST_A", "dlss");
	const RhiEnvOnce a("RR_ENV_ONCE_TEST_A");
	CHECK(a.Get() != nullptr && std::strcmp(a.Get(), "dlss") == 0);
	Set_Env("RR_ENV_ONCE_TEST_A", "none");
	CHECK(a.Get() != nullptr && std::strcmp(a.Get(), "dlss") == 0);
	Set_Env("RR_ENV_ONCE_TEST_A", nullptr);
	CHECK(a.Get() != nullptr && std::strcmp(a.Get(), "dlss") == 0);

	// An unset variable stays unset (nullptr, as getenv gives), also when it is set later.
	Set_Env("RR_ENV_ONCE_TEST_B", nullptr);
	const RhiEnvOnce b("RR_ENV_ONCE_TEST_B");
	CHECK(b.Get() == nullptr);
	Set_Env("RR_ENV_ONCE_TEST_B", "0.5");
	CHECK(b.Get() == nullptr);

	// Set but empty: an empty string, not nullptr.
	Set_Env("RR_ENV_ONCE_TEST_C", "");
	const RhiEnvOnce c("RR_ENV_ONCE_TEST_C");
#ifndef _WIN32	// (_putenv_s with "" removes the variable on Windows)
	CHECK(c.Get() != nullptr && c.Get()[0] == 0);
#endif

	if (Failures != 0) {
		std::printf("%d check(s) failed\n", Failures);
		return 1;
	}
	std::printf("env once tests passed\n");
	return 0;
}
