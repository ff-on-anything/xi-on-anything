"""XI_DIV32's div and idiv (recomp/x86c.py) against the 64-bit forms.

Both forms are generated from the translator for `div S` and `idiv S`,
compiled into one C program, and run over edge cases and a million random
operands. Results and divide errors must be the same. Needs capstone and a
C compiler (cc, or CC).

  python3 tests/tools/div32_test.py
"""
import os
import subprocess
import sys
import tempfile
import types

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'recomp'))
import x86c  # noqa: E402  pylint: disable=wrong-import-position

MAIN = r'''
static uint64_t g_seed = 88172645463325252ull;
static long g_bad, g_checked;

static uint32_t rnd(void)
{
	g_seed ^= g_seed << 13;
	g_seed ^= g_seed >> 7;
	g_seed ^= g_seed << 17;
	return (uint32_t)g_seed;
}

typedef int (*Div)(uint32_t *, uint32_t *, uint32_t);

static void pair(const char *what, Div f, Div g, uint32_t a, uint32_t d,
		 uint32_t v)
{
	uint32_t a1 = a, d1 = d, a2 = a, d2 = d;
	int e1 = f(&a1, &d1, v), e2 = g(&a2, &d2, v);

	++g_checked;
	if ((e1 != e2 || (!e1 && (a1 != a2 || d1 != d2))) && g_bad++ < 10)
		printf("%s %08x:%08x by %08x: %d %08x %08x, 64-bit %d %08x %08x\n",
		       what, d, a, v, e2, a2, d2, e1, a1, d1);
}

static void one(uint32_t a, uint32_t d, uint32_t v)
{
	pair("div", div_old, div_new, a, d, v);
	pair("idiv", idiv_old, idiv_new, a, d, v);
}

int main(void)
{
	static const uint32_t e[] = { 0, 1, 2, 3, 7, 10, 12345, 0xFFFF,
		0x10000, 0x7FFFFFFE, 0x7FFFFFFF, 0x80000000, 0x80000001,
		0xDEADBEEF, 0xFFFFFFFE, 0xFFFFFFFF };
	const unsigned int n = sizeof(e) / sizeof(e[0]);

	for (unsigned int i = 0; i < n; ++i)
		for (unsigned int j = 0; j < n; ++j)
			for (unsigned int k = 0; k < n; ++k) {
				one(e[i], e[j], e[k]);
				one(e[i], (uint32_t)((int32_t)e[i] >> 31), e[k]);
			}
	for (long i = 0; i < 1000000; ++i) {
		uint32_t a = rnd(), v = rnd() >> (rnd() & 31), pick = rnd() & 3;
		uint32_t d = pick == 0 ? 0 :
			     pick == 1 ? (uint32_t)((int32_t)a >> 31) :
			     pick == 2 ? rnd() >> (rnd() & 31) : rnd();

		one(a, d, v);
	}
	printf("div32: %ld cases, %ld differ\n", g_checked, g_bad);
	return g_bad != 0;
}
'''


class _Operands:
    """What muldiv asks of a FunctionTranslator for a register operand."""
    div32 = staticmethod(x86c.FunctionTranslator.div32)
    idiv32 = staticmethod(x86c.FunctionTranslator.idiv32)

    @staticmethod
    def rd(*args):
        del args
        return 'S'

    @staticmethod
    def bits_of(*args):
        del args
        return 32


def forms():
    """C functions div_old, idiv_old, div_new and idiv_new."""
    ins = types.SimpleNamespace(operands=[object()], address=0x1234)
    out = []
    for new in (False, True):
        x86c.DIV32 = new
        for mn in ('div', 'idiv'):
            body = x86c.FunctionTranslator.muldiv(_Operands(), ins, mn)
            form = 'new' if new else 'old'
            out.append(f'static int {mn}_{form}'
                       '(uint32_t *pa, uint32_t *pd, uint32_t S)\n{\n'
                       '\tuint32_t eax = *pa, edx = *pd;\n\tint fault = 0;\n')
            out += ['\t' + line for line in body]
            out.append('out:\n\t*pa = eax;\n\t*pd = edx;\n'
                       '\treturn fault;\n}\n')
    return '\n'.join(out)


def main():
    head = ('#include <stdint.h>\n#include <stdio.h>\n'
            '#define RT_DIVIDE(a) do { fault = 1; goto out; } while (0)\n')
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = os.path.join(tmp, 'div32.c'), os.path.join(tmp, 'div32')
        with open(src, 'w', encoding='utf-8') as f:
            f.write(head + forms() + MAIN)
        cc = os.environ.get('CC', 'cc').split()
        subprocess.run(cc + ['-O2', '-o', exe, src], check=True)
        return subprocess.run([exe], check=False).returncode


if __name__ == '__main__':
    sys.exit(main())
