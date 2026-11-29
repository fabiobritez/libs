/*
 * mmio_check - board test of the mmio library.
 *
 * By default it touches no FPGA register. It runs the PC tests on a file in
 * /tmp (the only place the GCC 4.8.3 code of the library runs) and opens
 * and closes a window on /dev/mem at the lightweight HPS-to-FPGA bridge
 * without reading or writing through it.
 *
 * Only on request: -r reads registers and -w writes one, at addresses that
 * must come from the FPGA design. A read of an address with no component
 * can hang the SoC.
 *
 * Exit status: 0 if every check passed, 1 otherwise. Lines marked "ok" or
 * "FAIL" are checks; everything else is a report.
 */
#define MMIO_CHECK
#include "../test/test_mmio.c"

#include <sys/utsname.h>

#define DEV_DEFAULT "/dev/mem"
#define TMP_DEFAULT "/tmp"
#define ACTIONS_MAX 32

/* Accesses from the command line, in order. */
struct action {
	int write;
	unsigned long addr;
	uint32_t val;
};

static struct {
	const char *dev;
	const char *tmp;
	struct action act[ACTIONS_MAX];
	unsigned n_act;
	int writes;
} opt;

/* --- /dev/mem, mapping only --------------------------------------------- */

static void hint(int r)
{
	if (r == -EACCES || r == -EPERM)
		printf("  (run it as root; with -EPERM the kernel may also refuse the range: CONFIG_STRICT_DEVMEM)\n");
}

/* dev is resolved: it is what /proc/self/maps shows. */
static void dev_map(const char *dev)
{
	struct mmio *w = NULL;
	char buf[32];
	long m;
	int r;

	printf("\n%s at the bridge: map and unmap, no access\n", dev);
	r = mmio_open(dev, BRIDGE_BASE, BRIDGE_SIZE, &w);
	printf("  open 0x%08lX, 0x%lX bytes: %s\n", BRIDGE_BASE, BRIDGE_SIZE,
	       rstr(r, buf, sizeof(buf)));
	check("open the whole bridge (2 MB)", r == 0);
	hint(r);
	if (r == 0) {
		m = mapped_bytes(dev);
		printf("  /proc/self/maps: %ld bytes of %s mapped\n", m, dev);
		if (m >= 0)
			check("... maps 2 MB, not more", m == (long)BRIDGE_SIZE);
		check("close", mmio_close(w) == 0);
		m = mapped_bytes(dev);
		if (m >= 0)
			check("nothing left mapped after close", m == 0);
	}

	r = mmio_open(dev, BRIDGE_BASE + 0x10, 16, &w);
	printf("  open 0x%08lX, 16 bytes: %s\n", BRIDGE_BASE + 0x10,
	       rstr(r, buf, sizeof(buf)));
	check("open 16 bytes at 0xFF200010 (not page-aligned)", r == 0);
	if (r == 0) {
		m = mapped_bytes(dev);
		if (m >= 0)
			check("... maps one page", m == (long)page);
		check("close", mmio_close(w) == 0);
	}
}

/* --- accesses on request ------------------------------------------------ */

static void accesses(const char *dev)
{
	struct mmio *w;
	struct action *a;
	char buf[32];
	uint32_t v;
	unsigned i;
	int r;

	printf("\nAccesses on request (%s)\n", dev);
	for (i = 0; i < opt.n_act; i++) {
		a = &opt.act[i];
		w = NULL;
		/*
		 * A 4-byte window: the whole page is mapped, but only this
		 * word is reachable through the API.
		 */
		r = mmio_open(dev, a->addr, 4, &w);
		if (r) {
			printf("  open 0x%08lX: %s\n", a->addr,
			       rstr(r, buf, sizeof(buf)));
			check("open", 0);
			hint(r);
			continue;
		}
		if (a->write) {
			printf("  write 0x%08lX = 0x%08X ...\n", a->addr, a->val);
			r = mmio_write32(w, 0, a->val);
			printf("  write 0x%08lX: %s\n", a->addr,
			       rstr(r, buf, sizeof(buf)));
		} else {
			printf("  read  0x%08lX ...\n", a->addr);
			v = SENTINEL;
			r = mmio_read32(w, 0, &v);
			if (r)
				printf("  read  0x%08lX: %s\n", a->addr,
				       rstr(r, buf, sizeof(buf)));
			else
				printf("  read  0x%08lX = 0x%08X\n", a->addr, v);
		}
		check(a->write ? "write32" : "read32", r == 0);
		check("close", mmio_close(w) == 0);
	}
}

/* --- main --------------------------------------------------------------- */

static void usage(const char *argv0)
{
	printf("usage: %s [-r addr]... [-w addr=value] [-t dir] [-d path]\n"
	       "  -r addr        read the register at addr (repeat for several)\n"
	       "  -w addr=value  WRITE value to the register at addr (once)\n"
	       "                 numbers in hex with 0x (0xFF200010); addr a\n"
	       "                 multiple of 4 inside the bridge, 0x%08lX-0x%08lX\n"
	       "  -t dir         directory for the temporary files. Default %s\n"
	       "  -d path        file to map instead of %s (to try it on a PC)\n",
	       argv0, BRIDGE_BASE, BRIDGE_BASE + BRIDGE_SIZE - 1, TMP_DEFAULT,
	       DEV_DEFAULT);
}

/*
 * Hex with a mandatory 0x, nothing else: a bare 0010 would be octal to
 * strtoul, and a wrong address may have no component behind it.
 */
static int hex(const char *s, const char **end, unsigned long *v)
{
	unsigned long x = 0;
	unsigned d;
	int n = 0;

	if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X'))
		return -1;
	for (s += 2;; s++, n++) {
		if (*s >= '0' && *s <= '9')
			d = (unsigned)(*s - '0');
		else if (*s >= 'a' && *s <= 'f')
			d = (unsigned)(*s - 'a' + 10);
		else if (*s >= 'A' && *s <= 'F')
			d = (unsigned)(*s - 'A' + 10);
		else
			break;
		if (x > (ULONG_MAX - d) / 16)
			return -1;
		x = x * 16 + d;
	}
	if (!n)
		return -1;
	*end = s;
	*v = x;
	return 0;
}

/* "addr" or "addr=value" */
static int parse_action(const char *s, int write, struct action *a)
{
	unsigned long v;
	const char *end;

	a->write = write;
	if (hex(s, &end, &a->addr))
		return -1;
	if (write) {
		if (*end != '=' || hex(end + 1, &end, &v) || v > 0xffffffffUL)
			return -1;
		a->val = (uint32_t)v;
	}
	if (*end || a->addr % 4)
		return -1;
	/* Only the bridge: a typo must not reach SDRAM or an HPS peripheral. */
	if (a->addr < BRIDGE_BASE || a->addr >= BRIDGE_BASE + BRIDGE_SIZE)
		return -1;
	return 0;
}

static int parse(int argc, char **argv)
{
	int c;

	opt.dev = DEV_DEFAULT;
	opt.tmp = TMP_DEFAULT;
	while ((c = getopt(argc, argv, "r:w:t:d:h")) != -1) {
		switch (c) {
		case 'r':
		case 'w':
			if (opt.n_act == ACTIONS_MAX)
				return -1;
			if (c == 'w' && opt.writes++)
				return -1;
			if (parse_action(optarg, c == 'w', &opt.act[opt.n_act]))
				return -1;
			opt.n_act++;
			break;
		case 't':
			opt.tmp = optarg;
			break;
		case 'd':
			opt.dev = optarg;
			break;
		default:
			return -1;
		}
	}
	return optind == argc ? 0 : -1;
}

int main(int argc, char **argv)
{
	struct utsname u;
	char *dev;
	unsigned i;

	/* Lines must reach the file even if the program dies halfway. */
	setvbuf(stdout, NULL, _IOLBF, 0);

	printf("mmio_check %s\n", mmio_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	/* /proc/self/maps shows the resolved path. */
	dev = realpath(opt.dev, NULL);
	printf("options: dev %s, tmp %s", dev ? dev : opt.dev, opt.tmp);
	for (i = 0; i < opt.n_act; i++)
		printf(", %s 0x%08lX", opt.act[i].write ? "WRITE" : "read",
		       opt.act[i].addr);
	printf("\nbuilt with GCC %s\n", __VERSION__);
	if (uname(&u) == 0)
		printf("kernel %s %s, euid %u\n", u.release, u.machine,
		       (unsigned)geteuid());

	timeout_on();
	file_tests(opt.tmp);
	dev_map(dev ? dev : opt.dev);
	/* A hang from here on is the hardware's: a signal does not fix it. */
	timeout_off();
	if (opt.n_act)
		accesses(dev ? dev : opt.dev);
	free(dev);

	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
