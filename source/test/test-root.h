/* Root skips every permission check, so a test of a folder that can't be read gives that up first. */

#ifndef TEST_ROOT_H
#define TEST_ROOT_H

#include <glib.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

/* For good. Root keeps its uid, since a test jail maps no other, and still owns its files, so the owner's bits are the ones that apply. programs is for the ones started after it too, which a jail may refuse. FALSE when root can't. */
static inline gboolean
test_drop_root_overrides (gboolean programs)
{
#ifdef __linux__
	static const int caps[] = { CAP_DAC_OVERRIDE, CAP_DAC_READ_SEARCH, CAP_FOWNER };
	struct __user_cap_header_struct header = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3];
	gsize i;

	if (syscall (SYS_capget, &header, data) != 0) {
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS (caps); i++) {
		/* What a program run by root gets back on its start. */
		if (programs && prctl (PR_CAPBSET_DROP, caps[i], 0, 0, 0) != 0) {
			return FALSE;
		}
		data[0].effective &= ~(1u << caps[i]);
		data[0].permitted &= ~(1u << caps[i]);
		data[0].inheritable &= ~(1u << caps[i]);
	}
	return syscall (SYS_capset, &header, data) == 0;
#else
	(void) programs;
	return FALSE;
#endif
}

#endif /* TEST_ROOT_H */
