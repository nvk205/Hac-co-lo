#ifndef CRYPTO_EVAL_H
#define CRYPTO_EVAL_H

#include <stdint.h>
#include <stdio.h>

/* Loai (kind) */
#define EVAL_KIND_128 1
#define EVAL_KIND_256 2

/* Doi bit cua KEY hay cua IV trong thi nghiem 1b / 1c */
#define EVAL_FLIP_KEY 0
#define EVAL_FLIP_IV  1

/* So vong cua pha khoi tao Dragon (spec: 16) */
#define EVAL_INIT_ROUNDS 16

/* Trang thai Dragon tai mot thoi diem: NLFSR 32 tu 32-bit + bo dem M 64-bit */
typedef struct {
    uint32_t B[32];
    uint64_t M;
} eval_state;

/* 0 = ban sao khoi tao trong crypto_eval khop 100% voi code cua nhom va khop
 * test vector chinh thuc; khac 0 = co khac biet (khong nen tin cac thi nghiem). */
int eval_selfcheck(void);

/* Thi nghiem 1a: mot cap khoa cu the (Key_2 = Key_1 dao bit cuoi cung).
 * Ghi bang theo vong ra csv (co the NULL). */
void eval_exp1_single(int kind, FILE *csv);

/* Thi nghiem 1b (target = EVAL_FLIP_KEY) hoac 1c (target = EVAL_FLIP_IV): thong ke tren
 * `trials` cap (key, iv) ngau nhien, moi lan dao lan luot TUNG bit cua key (hoac cua IV).
 * csv_rounds / csv_summary co the NULL. Tra ve so tieu chi KHONG dat (0 = dat het). */
int eval_exp1_stats(int kind, int target, int trials, FILE *csv_rounds, FILE *csv_summary);

/* Thi nghiem 2: 1 MiB keystream cua mot khoa, roi lap lai voi `num_keys` khoa
 * ngau nhien. csv_bytes (256 dong), csv_many (1 dong moi khoa) co the NULL.
 * Tra ve so tieu chi KHONG dat (0 = dat het). */
int eval_exp2(int num_keys, FILE *csv_bytes, FILE *csv_many);

/* Thi nghiem 3: minh hoa tan cong dung lai IV. Tra ve so tieu chi KHONG dat. */
int eval_exp3(void);

/* Ham dem bit (ten theo bang phan cong cua nhom) */
int dem_bit_1(uint64_t x);                                                     /* so bit 1 trong x       */
int dem_bit_khac_nhau(const uint32_t *a, const uint32_t *b, int so_tu);        /* khoang cach Hamming    */

/* Ham tien ich thong ke (dung duoc o noi khac, vi du GUI/test) */
double eval_erfc_p_monobit(unsigned long long ones, unsigned long long nbits);
double eval_chi2_pvalue(double chi2, int dof);

#endif /* CRYPTO_EVAL_H */