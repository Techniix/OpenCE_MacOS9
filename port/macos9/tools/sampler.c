/*
SAMPLER.C

Where the bench's programs (bench_game.py) spend their time: with
HALO_SAMPLES=<file> the place of the program is noted a thousand times a
second of processor time, from HALO_SAMPLES_AFTER seconds on, and written to
the file as it ends or every 20,000 samples. tools/samples.py names them.
*/

#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>

static unsigned int samples[20000];
static volatile int count;
static int file = -1;

static void sampled(int signal, siginfo_t *information, void *context)
{
	const ucontext_t *place = context;

	(void)signal;
	(void)information;
#ifdef __powerpc__
	samples[count++] = (unsigned int)((const unsigned long *)place->uc_mcontext.uc_regs)[32];
#else
	samples[count++] = (unsigned int)place->uc_mcontext.gregs[REG_EIP];
#endif
	if (count == (int)(sizeof(samples) / sizeof(*samples)))
	{
		if (write(file, samples, sizeof(samples)) < 0)
			file = -1;
		count = 0;
	}
}

__attribute__((constructor)) static void sampler_start(void)
{
	const char *name = getenv("HALO_SAMPLES"), *after = getenv("HALO_SAMPLES_AFTER");
	struct sigaction action = { 0 };
	struct itimerval interval = { { 0, 1000 }, { after ? atoi(after) : 0, 1000 } };

	if (!name)
		return;
	file = open(name, O_CREAT | O_TRUNC | O_WRONLY, 0644);
	action.sa_sigaction = sampled;
	action.sa_flags = SA_SIGINFO | SA_RESTART;
	sigaction(SIGPROF, &action, NULL);
	setitimer(ITIMER_PROF, &interval, NULL);
}
