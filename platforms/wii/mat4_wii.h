/* Row-major 4x4 products on Broadway. */
#ifndef XI_MAT4_WII_H
#define XI_MAT4_WII_H

/*
 * GCC rounds the second product first and fuses the first into it.
 * Both lanes must follow the same order. The right matrix stays in
 * f0 through f7, so either input can also hold the output. GQR0 must
 * be set for floats and all rows must be word aligned.
 */
#define WII_MAT_ROW(o)                \
	"psq_l 8," o "(%1),0,0\n\t"   \
	"psq_l 9," o "+8(%1),0,0\n\t" \
	"ps_muls1 10,2,8\n\t"         \
	"ps_muls1 11,3,8\n\t"         \
	"ps_madds0 10,0,8,10\n\t"     \
	"ps_madds0 11,1,8,11\n\t"     \
	"ps_madds0 10,4,9,10\n\t"     \
	"ps_madds0 11,5,9,11\n\t"     \
	"ps_madds1 10,6,9,10\n\t"     \
	"ps_madds1 11,7,9,11\n\t"     \
	"psq_st 10," o "(%0),0,0\n\t" \
	"psq_st 11," o "+8(%0),0,0\n\t"
static inline void wii_mat_mul(float *out, const float *a, const float *b)
{
	__asm__ volatile("psq_l 0,0(%2),0,0\n\t"
			 "psq_l 1,8(%2),0,0\n\t"
			 "psq_l 2,16(%2),0,0\n\t"
			 "psq_l 3,24(%2),0,0\n\t"
			 "psq_l 4,32(%2),0,0\n\t"
			 "psq_l 5,40(%2),0,0\n\t"
			 "psq_l 6,48(%2),0,0\n\t"
			 "psq_l 7,56(%2),0,0\n\t" WII_MAT_ROW("0")
				 WII_MAT_ROW("16") WII_MAT_ROW("32")
					 WII_MAT_ROW("48")
			 :
			 : "b"(out), "b"(a), "b"(b)
			 : "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6",
			   "fr7", "fr8", "fr9", "fr10", "fr11", "memory");
}
#undef WII_MAT_ROW

#endif
