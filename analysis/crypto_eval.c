#define _POSIX_C_SOURCE 200809L      /* mkdir() khi bien dich voi -std=c99 (khong anh huong Windows) */
#include "crypto_eval.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <time.h>
#if defined(_WIN32)
#  include <direct.h>
#  define EVAL_MKDIR(d) _mkdir(d)
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#  define EVAL_MKDIR(d) mkdir((d), 0755)
#endif

/* API cong khai cua nhom */
#include "dragon.h"          /* Dragon_Ctx, dragon_init_ctx, dragon_generate_keystream */
#include "dragon_init.h"     /* init_key                                               */
#include "dragon_f.h"        /* dragon_F                                               */
#include "dragon_cipher.h"   /* dragon_xcrypt_buffer                                   */

/* ====================================================================
 * 1. CAC HAM NHO GOI THANG VAO CODE CUA NHOM
 *    Cac ham nho ben duoi goi truc tiep dragon_init_ctx, init_key va
 *    dragon_generate_keystream; dragon_F va dragon_xcrypt_buffer duoc goi thang
 *    tai noi can dung.
 * ================================================================== */

/* Tham so n cua init_key (xem dragon_init.c): n = 1 -> 128 bit, n = 0 -> 256 bit */
#define INIT_KEY_MODE_128 1
#define INIT_KEY_MODE_256 0

/* Bo dem M cua nhom: M_H = nua CAO 32 bit, M_L = nua THAP 32 bit
 * (khop cach dragon_generate_keystream dung: e = B30 ^ M_H, f = B31 ^ M_L) */
static uint64_t eval_M(const Dragon_Ctx *c)
{
    return ((uint64_t)c->M_H << 32) | (uint64_t)c->M_L;
}

/* Khoi tao W bang init_key tu key/iv (mang tu 32 bit: 4 tu cho 128-bit, 8 tu cho 256-bit) */
static void khoi_tao_ctx(int kind, const uint32_t *key, const uint32_t *iv, Dragon_Ctx *W)
{
    Dragon_Ctx k, v;
    int nw = (kind == EVAL_KIND_128) ? 4 : 8;
    dragon_init_ctx(&k); dragon_init_ctx(&v); dragon_init_ctx(W);
    memcpy(k.B, key, (size_t)nw * sizeof(uint32_t));
    memcpy(v.B, iv,  (size_t)nw * sizeof(uint32_t));
    init_key(&k, &v, W, kind == EVAL_KIND_128 ? INIT_KEY_MODE_128 : INIT_KEY_MODE_256);
}

/* Mot nhip keystream 64 bit = a' || e' (dragon_generate_keystream tra ve hai tu 32 bit) */
static void lay_nhip_keystream(Dragon_Ctx *c, uint64_t *z)
{
    uint32_t w1, w2;
    dragon_generate_keystream(c, &w1, &w2);
    *z = ((uint64_t)w1 << 32) | (uint64_t)w2;
}

/* ====================================================================
 * 2. TIEN ICH
 * ================================================================== */
/* So bit 1 trong x (x 64 bit; gia tri 32 bit cung dung duoc) */
int dem_bit_1(uint64_t x)
{
    x = x - ((x >> 1) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2) & 0x3333333333333333ULL);
    x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
    return (int)((x * 0x0101010101010101ULL) >> 56);
}

/* So bit khac nhau (khoang cach Hamming) giua hai mang `so_tu` tu 32 bit */
int dem_bit_khac_nhau(const uint32_t *a, const uint32_t *b, int so_tu)
{
    int i, d = 0;
    for (i = 0; i < so_tu; i++) d += dem_bit_1((uint64_t)(a[i] ^ b[i]));
    return d;
}

/* Bo sinh so gia ngau nhien xorshift64*: hat giong co dinh de CHAY LAI RA DUNG SO */
static uint64_t rng_s = 0x9E3779B97F4A7C15ULL;
static void rng_seed(uint64_t s) { rng_s = s ? s : 0x9E3779B97F4A7C15ULL; }
static uint64_t rng_next(void)
{
    rng_s ^= rng_s >> 12;
    rng_s ^= rng_s << 25;
    rng_s ^= rng_s >> 27;
    return rng_s * 0x2545F4914F6CDD1DULL;
}
/* Sinh n64 so 64 bit roi tach thanh 2*n64 tu 32 bit (tu cao truoc) */
static void rng_words32(uint32_t *w, int n64)
{
    int i;
    for (i = 0; i < n64; i++) {
        uint64_t x = rng_next();
        w[2 * i]     = (uint32_t)(x >> 32);
        w[2 * i + 1] = (uint32_t)x;
    }
}

/* Dao bit thu idx cua mang tu 32 bit. Quy uoc: idx = 0 la bit CAO NHAT cua w[0];
 * idx = bits-1 la bit CUOI CUNG (bit thap nhat cua tu cuoi). */
static void flip_bit(uint32_t *w, int idx)
{
    w[idx / 32] ^= 1u << (31 - (idx % 32));
}

static int words_of(int kind) { return kind == EVAL_KIND_128 ? 4 : 8; }       /* so tu 32 bit cua key */
static int bits_of(int kind)  { return kind == EVAL_KIND_128 ? 128 : 256; }
static const char *name_of(int kind) { return kind == EVAL_KIND_128 ? "Dragon-128" : "Dragon-256"; }

static void print_words(const char *label, const uint32_t *w, int n)
{
    int i;
    printf("%s", label);
    for (i = 0; i < n; i++) printf("%08X", (unsigned)w[i]);
    printf("\n");
}

/* mang tu 32 bit -> mang byte big-endian (de goi dragon_xcrypt_buffer) */
static void words_to_bytes(const uint32_t *w, int nw, uint8_t *out)
{
    int i;
    for (i = 0; i < nw; i++) {
        out[4 * i]     = (uint8_t)(w[i] >> 24);
        out[4 * i + 1] = (uint8_t)(w[i] >> 16);
        out[4 * i + 2] = (uint8_t)(w[i] >> 8);
        out[4 * i + 3] = (uint8_t)w[i];
    }
}

/* In mot tieu chi dat / khong dat; tra ve 0 neu dat, 1 neu khong dat (de cong don) */
static int tieu_chi(int dat, const char *fmt, ...)
{
    va_list ap;
    printf("    [%s] ", dat ? "DAT" : "KHONG DAT");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    return dat ? 0 : 1;
}

/* Tao thu muc (va cac thu muc cha) neu chua co; bo qua loi "da ton tai" */
static void ensure_dir(const char *path)
{
    char tmp[512];
    size_t i, n = strlen(path);
    if (n == 0 || n >= sizeof tmp) return;
    memcpy(tmp, path, n + 1);
    for (i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\' || tmp[i] == '\0') {
            char c = tmp[i];
            tmp[i] = '\0';
            if (!(i == 2 && tmp[1] == ':'))       /* bo qua "C:" cua duong dan Windows */
                EVAL_MKDIR(tmp);
            tmp[i] = c;
        }
    }
}

/* Mo file csv trong thu muc dir; tra ve NULL (va canh bao) neu khong mo duoc */
static FILE *open_csv(const char *dir, const char *name)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "w");
    if (!f) printf("(canh bao: khong tao duoc %s, chi in ra man hinh)\n", path);
    return f;
}

/* ====================================================================
 * 3. BAN SAO PHA KHOI TAO CO "CHUP ANH" SAU TUNG VONG
 *    Viet doc lap tu dac ta Dragon (nap W0..W7 roi 16 vong F), luu lai (B[0..31], M)
 *    truoc vong 1 va sau moi vong 1..16.  eval_selfcheck() chung minh ban sao nay
 *    == init_key() cua nhom == test vector chinh thuc.
 *    W0..W7 la W[0..3], W[4..7], ..., W[28..31] (moi W = 4 tu 32 bit, W[0] la tu cao nhat).
 * ================================================================== */
static void swap_half4(uint32_t out[4], const uint32_t in[4])   /* k' : doi cho hai nua 64 bit */
{
    out[0] = in[2]; out[1] = in[3]; out[2] = in[0]; out[3] = in[1];
}

static void build_W(int kind, const uint32_t *key, const uint32_t *iv, uint32_t W[32])
{
    int j;
    if (kind == EVAL_KIND_128) {
        uint32_t kp[4], ip[4];
        swap_half4(kp, key);                  /* k'  */
        swap_half4(ip, iv);                   /* iv' */
        for (j = 0; j < 4; j++) {
            W[ 0 + j] = key[j];               /* W0 = k          */
            W[ 4 + j] = kp[j] ^ ip[j];        /* W1 = k' ^ iv'   */
            W[ 8 + j] = iv[j];                /* W2 = iv         */
            W[12 + j] = key[j] ^ ip[j];       /* W3 = k  ^ iv'   */
            W[16 + j] = kp[j];                /* W4 = k'         */
            W[20 + j] = key[j] ^ iv[j];       /* W5 = k  ^ iv    */
            W[24 + j] = ip[j];                /* W6 = iv'        */
            W[28 + j] = kp[j] ^ iv[j];        /* W7 = k' ^ iv    */
        }
    } else {
        for (j = 0; j < 8; j++) {             /* K | K^IV | ~(K^IV) | IV, moi muc 256 bit = 8 tu */
            W[ 0 + j] = key[j];
            W[ 8 + j] = key[j] ^ iv[j];
            W[16 + j] = ~(key[j] ^ iv[j]);
            W[24 + j] = iv[j];
        }
    }
}

/* snap[0] = trang thai truoc vong 1;  snap[r] = sau vong r (r = 1..16) */
static void init_trace(int kind, const uint32_t *key, const uint32_t *iv, eval_state snap[EVAL_INIT_ROUNDS + 1])
{
    uint32_t W[32], A[6], nw[4];
    uint64_t M = 0x0000447261676F6EULL;           /* "Dragon" */
    int r, j;

    build_W(kind, key, iv, W);
    memcpy(snap[0].B, W, sizeof W); snap[0].M = M;
    for (r = 1; r <= EVAL_INIT_ROUNDS; r++) {
        for (j = 0; j < 4; j++)                   /* a||b||c||d = W0 ^ W6 ^ W7 */
            A[j] = W[j] ^ W[24 + j] ^ W[28 + j];
        A[4] = (uint32_t)(M >> 32);               /* e||f = M */
        A[5] = (uint32_t)M;
        dragon_F(&A[0], &A[1], &A[2], &A[3], &A[4], &A[5]);
        for (j = 0; j < 4; j++)                   /* W0 moi = F(...) ^ W4 (W4 cu, truoc khi dich) */
            nw[j] = A[j] ^ W[16 + j];
        memmove(W + 4, W, 28 * sizeof(uint32_t)); /* Wi <- W(i-1), i = 7..1 */
        memcpy(W, nw, sizeof nw);                 /* roi moi dat W0 moi */
        M = ((uint64_t)A[4] << 32) | A[5];        /* M <- e'||f' */
        memcpy(snap[r].B, W, sizeof W); snap[r].M = M;
    }
}

/* Mot nhip keystream tu eval_state (dung trong selfcheck de kiem tra ca M) */
static void eval_next(eval_state *s, uint64_t *z)
{
    uint32_t A[6];
    int i;
    A[0] = s->B[0];  A[1] = s->B[9];  A[2] = s->B[16];  A[3] = s->B[19];
    A[4] = s->B[30] ^ (uint32_t)(s->M >> 32);
    A[5] = s->B[31] ^ (uint32_t)s->M;
    dragon_F(&A[0], &A[1], &A[2], &A[3], &A[4], &A[5]);
    for (i = 31; i >= 2; i--) s->B[i] = s->B[i - 2];
    s->B[0] = A[1];
    s->B[1] = A[2];
    s->M += 1;
    *z = ((uint64_t)A[0] << 32) | A[4];
}

/* ====================================================================
 * 4. TU KIEM TRA: ban sao == code cua nhom == test vector chinh thuc
 * ================================================================== */
int eval_selfcheck(void)
{
    static const uint32_t K128[4] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u };
    static const uint32_t K256[8] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u,
                                      0x88889999u, 0xAAAABBBBu, 0xCCCCDDDDu, 0xEEEEFFFFu };
    static const uint8_t KS128[8] = { 0x99, 0xB3, 0xAA, 0x14, 0xB6, 0x3B, 0xD0, 0x2F };
    static const uint8_t KS256[8] = { 0xBC, 0x02, 0x07, 0x67, 0xDC, 0x48, 0xDA, 0xE3 };
    eval_state snap[EVAL_INIT_ROUNDS + 1], s;
    Dragon_Ctx W;
    uint32_t key[8], iv[8];
    uint8_t kb[32], zero[8], out[8];
    uint64_t z, z2;
    int fails = 0, ok, i, t, kind;

    /* (a) test vector chinh thuc eSTREAM, tu nhip keystream dau (muc thap: init_key + generate) */
    khoi_tao_ctx(EVAL_KIND_128, K128, K128, &W); lay_nhip_keystream(&W, &z);
    ok = (z == 0x99B3AA14B63BD02FULL);
    printf("  [%s] vector eSTREAM 128-bit: nhip keystream dau = 99B3AA14B63BD02F\n", ok ? "PASS" : "FAIL"); fails += !ok;
    khoi_tao_ctx(EVAL_KIND_256, K256, K256, &W); lay_nhip_keystream(&W, &z);
    ok = (z == 0xBC020767DC48DAE3ULL);
    printf("  [%s] vector eSTREAM 256-bit: nhip keystream dau = BC020767DC48DAE3\n", ok ? "PASS" : "FAIL"); fails += !ok;

    /* (b) cung vector, nhung qua ham muc cao dragon_xcrypt_buffer (kiem tra ca quy uoc byte -> tu 32 bit) */
    memset(zero, 0, sizeof zero);
    words_to_bytes(K128, 4, kb);
    ok = (dragon_xcrypt_buffer(kb, kb, 128, zero, out, 8) == 0 && memcmp(out, KS128, 8) == 0);
    printf("  [%s] dragon_xcrypt_buffer 128-bit: ma hoa 8 byte 0 = 99 B3 AA 14 B6 3B D0 2F\n", ok ? "PASS" : "FAIL"); fails += !ok;
    words_to_bytes(K256, 8, kb);
    ok = (dragon_xcrypt_buffer(kb, kb, 256, zero, out, 8) == 0 && memcmp(out, KS256, 8) == 0);
    printf("  [%s] dragon_xcrypt_buffer 256-bit: ma hoa 8 byte 0 = BC 02 07 67 DC 48 DA E3\n", ok ? "PASS" : "FAIL"); fails += !ok;

    /* (c) ban sao khoi tao (B va M) == code cua nhom tren du lieu ngau nhien, roi 4 nhip keystream */
    rng_seed(12345);
    ok = 1;
    for (t = 0; t < 60 && ok; t++) {
        kind = (t & 1) ? EVAL_KIND_256 : EVAL_KIND_128;
        rng_words32(key, 4); rng_words32(iv, 4);
        init_trace(kind, key, iv, snap);
        khoi_tao_ctx(kind, key, iv, &W);
        if (memcmp(snap[EVAL_INIT_ROUNDS].B, W.B, sizeof W.B) != 0) ok = 0;
        if (snap[EVAL_INIT_ROUNDS].M != eval_M(&W)) ok = 0;
        s = snap[EVAL_INIT_ROUNDS];
        for (i = 0; i < 4 && ok; i++) {
            eval_next(&s, &z);
            lay_nhip_keystream(&W, &z2);
            if (z != z2) ok = 0;
        }
    }
    printf("  [%s] ban sao khoi tao == code cua nhom: B, M va 4 nhip keystream (60 cap key/IV ngau nhien, 128 va 256 bit)\n", ok ? "PASS" : "FAIL"); fails += !ok;

    /* (d) vong 0: khoang cach ban dau khi dao 1 bit key (kiem tra quy luat nap W) */
    rng_words32(key, 4); rng_words32(iv, 4);
    {
        eval_state a[EVAL_INIT_ROUNDS + 1], b[EVAL_INIT_ROUNDS + 1];
        uint32_t key2[8];
        memcpy(key2, key, sizeof key2); flip_bit(key2, 127);
        init_trace(EVAL_KIND_128, key, iv, a); init_trace(EVAL_KIND_128, key2, iv, b);
        ok = (dem_bit_khac_nhau(a[0].B, b[0].B, 32) == 6);
        printf("  [%s] 128-bit: dao 1 bit key -> trang thai ban dau khac dung 6 bit (key co mat trong 6/8 tu W)\n", ok ? "PASS" : "FAIL"); fails += !ok;
        memcpy(key2, key, sizeof key2); flip_bit(key2, 255);
        init_trace(EVAL_KIND_256, key, iv, a); init_trace(EVAL_KIND_256, key2, iv, b);
        ok = (dem_bit_khac_nhau(a[0].B, b[0].B, 32) == 3);
        printf("  [%s] 256-bit: dao 1 bit key -> trang thai ban dau khac dung 3 bit (key co mat trong 3/8 tu W)\n", ok ? "PASS" : "FAIL"); fails += !ok;
    }

    /* (e) ham dem bit va ham thong ke, doi chieu voi gia tri biet truoc (NIST SP 800-22, scipy) */
    {
        static const uint32_t A1[2] = { 0xF0F0F0F0u, 0x00000001u }, A2[2] = { 0x0F0F0F0Fu, 0x00000001u };
        static const struct { double x; int k; double p; } CH[] = {
            { 200.0, 255, 9.954254445419519e-01 }, { 255.0, 255, 4.882225217704064e-01 },
            { 260.0, 255, 4.015059256961979e-01 }, { 288.49, 255, 7.327617105306561e-02 },
            { 330.0, 255, 1.067320119612161e-03 }, { 400.0, 255, 1.660002524412340e-08 },
            { 3.841459, 1, 4.999999465319563e-02 }, { 7.814728, 3, 4.999999783196615e-02 },
            { 1.0, 10, 9.998278843700441e-01 } };
        double maxerr = 0;
        size_t j;
        ok = dem_bit_1(0) == 0 && dem_bit_1(0xFFFFFFFFFFFFFFFFULL) == 64 && dem_bit_1(0x8000000000000001ULL) == 2
             && dem_bit_1(0xF0F0u) == 8 && dem_bit_khac_nhau(A1, A2, 2) == 32;
        printf("  [%s] dem_bit_1 va dem_bit_khac_nhau cho dung tren cac gia tri biet truoc\n", ok ? "PASS" : "FAIL"); fails += !ok;
        ok = fabs(eval_erfc_p_monobit(42, 100) - 0.109598583399116) < 1e-9;
        printf("  [%s] Monobit: vi du cua NIST SP 800-22 (n = 100, 42 bit 1) cho p = 0.109599\n", ok ? "PASS" : "FAIL"); fails += !ok;
        for (j = 0; j < sizeof CH / sizeof CH[0]; j++) {
            double e = fabs(eval_chi2_pvalue(CH[j].x, CH[j].k) - CH[j].p) / CH[j].p;
            if (e > maxerr) maxerr = e;
        }
        ok = maxerr < 1e-8;
        printf("  [%s] Chi-binh-phuong: p-value khop scipy tren %u diem (sai so tuong doi lon nhat %.1e)\n",
               ok ? "PASS" : "FAIL", (unsigned)(sizeof CH / sizeof CH[0]), maxerr); fails += !ok;
    }
    return fails;
}

/* ====================================================================
 * 5. THI NGHIEM 1 - HIEU UNG THAC DO (AVALANCHE)
 * ================================================================== */
#define KS_BLOCKS      16          /* 16 nhip x 64 bit = 1024 bit keystream     */
#define KS_COMPARE     1000        /* chi so sanh 1000 bit dau tien             */

/* Sinh 16 nhip keystream tu khoa (qua code cua nhom) */
static void sinh_keystream16(int kind, const uint32_t *key, const uint32_t *iv, uint64_t z[KS_BLOCKS])
{
    Dragon_Ctx W;
    int i;
    khoi_tao_ctx(kind, key, iv, &W);
    for (i = 0; i < KS_BLOCKS; i++) lay_nhip_keystream(&W, &z[i]);
}

/* So bit khac nhau trong 1000 bit dau. Thu tu bit: bit cao nhat cua z[0] la bit so 1.
 * 15 nhip day du = 960 bit, nhip thu 16 chi lay 40 bit cao nhat. */
static int ks_diff_1000(const uint64_t *z1, const uint64_t *z2)
{
    int i, d = 0;
    for (i = 0; i < 15; i++) d += dem_bit_1(z1[i] ^ z2[i]);
    d += dem_bit_1((z1[15] ^ z2[15]) >> 24);          /* 64 - 24 = 40 bit cao */
    return d;
}

void eval_exp1_single(int kind, FILE *csv)
{
    static const uint32_t K128[4] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u };
    static const uint32_t K256[8] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u,
                                      0x88889999u, 0xAAAABBBBu, 0xCCCCDDDDu, 0xEEEEFFFFu };
    const uint32_t *base = (kind == EVAL_KIND_128) ? K128 : K256;
    uint32_t key1[8], key2[8], iv[8];
    uint64_t z1[KS_BLOCKS], z2[KS_BLOCKS];
    eval_state s1[EVAL_INIT_ROUNDS + 1], s2[EVAL_INIT_ROUNDS + 1];
    int nb = bits_of(kind), nw = words_of(kind), r, dk;

    memcpy(key1, base, (size_t)nw * sizeof(uint32_t));
    memcpy(iv,   base, (size_t)nw * sizeof(uint32_t));   /* IV giong nhau; dung luon gia tri cua vector */
    memcpy(key2, key1, (size_t)nw * sizeof(uint32_t));
    flip_bit(key2, nb - 1);                        /* chi khac DUNG 1 bit: bit cuoi cung */

    init_trace(kind, key1, iv, s1);
    init_trace(kind, key2, iv, s2);
    sinh_keystream16(kind, key1, iv, z1);
    sinh_keystream16(kind, key2, iv, z2);
    dk = ks_diff_1000(z1, z2);

    printf("\n--- Thi nghiem 1a: %s, mot cap khoa cu the ---\n", name_of(kind));
    print_words("  Key_1 = ", key1, nw);
    print_words("  Key_2 = ", key2, nw);
    printf("          (Key_2 khac Key_1 dung 1 bit: bit cuoi cung, bit so %d)\n", nb - 1);
    print_words("  IV    = ", iv, nw);
    printf("  Vong | khac nhau trong B[0..31] (/1024) |    %%    | khac nhau trong M (/64)\n");
    printf("  -----+----------------------------------+---------+-----------------------\n");
    if (csv && ftell(csv) == 0) fprintf(csv, "kind,round,hamming_B,pct_B,hamming_M,pct_M\n");
    for (r = 0; r <= EVAL_INIT_ROUNDS; r++) {
        int dB = dem_bit_khac_nhau(s1[r].B, s2[r].B, 32);
        int dM = dem_bit_1(s1[r].M ^ s2[r].M);
        printf("  %4d | %32d | %7.2f | %21d\n", r, dB, 100.0 * dB / 1024.0, dM);
        if (csv) fprintf(csv, "%d,%d,%d,%.4f,%d,%.4f\n", nb, r, dB, 100.0 * dB / 1024.0, dM, 100.0 * dM / 64.0);
    }
    printf("  Keystream: %d / %d bit dau tien khac nhau (%.1f%%)\n", dk, KS_COMPARE, 100.0 * dk / KS_COMPARE);
}

int eval_exp1_stats(int kind, int target, int trials, FILE *csv_rounds, FILE *csv_summary)
{
    enum { R = EVAL_INIT_ROUNDS + 1 };
    double sum[R], sumsq[R], sumM[R];
    int mn[R], mx[R];
    double ks_sum = 0, ks_sumsq = 0, pos_ks[256], pos_b16[256];
    int ks_min = 1 << 30, ks_max = -1;
    int nb = bits_of(kind), nw = words_of(kind), t, p, r;
    long long n = 0;
    uint32_t key[8], key2[8], iv[8], iv2[8];
    uint64_t zb[KS_BLOCKS], z2[KS_BLOCKS];
    eval_state sb[R], s2[R];
    double pmin_ks = 1e9, pmax_ks = -1, pmin_b = 1e9, pmax_b = -1;
    int fails = 0;
    const char *doi = (target == EVAL_FLIP_KEY) ? "key" : "IV";

    for (r = 0; r < R; r++) { sum[r] = sumsq[r] = sumM[r] = 0; mn[r] = 1 << 30; mx[r] = -1; }
    for (p = 0; p < 256; p++) pos_ks[p] = pos_b16[p] = 0;
    rng_seed(20260101u + (uint64_t)kind + (target == EVAL_FLIP_KEY ? 0u : 1000u));   /* hat giong rieng cho thi nghiem IV */

    for (t = 0; t < trials; t++) {
        rng_words32(key, 4); rng_words32(iv, 4);       /* 4 so 64 bit = 8 tu 32 bit moi loai (nhu ban truoc) */
        init_trace(kind, key, iv, sb);
        sinh_keystream16(kind, key, iv, zb);
        for (p = 0; p < nb; p++) {
            int dk;
            memcpy(key2, key, (size_t)nw * sizeof(uint32_t));
            memcpy(iv2,  iv,  (size_t)nw * sizeof(uint32_t));
            if (target == EVAL_FLIP_KEY) flip_bit(key2, p); else flip_bit(iv2, p);
            init_trace(kind, key2, iv2, s2);
            sinh_keystream16(kind, key2, iv2, z2);
            for (r = 0; r < R; r++) {
                int d = dem_bit_khac_nhau(sb[r].B, s2[r].B, 32);
                sum[r] += d; sumsq[r] += (double)d * d; sumM[r] += dem_bit_1(sb[r].M ^ s2[r].M);
                if (d < mn[r]) mn[r] = d;
                if (d > mx[r]) mx[r] = d;
            }
            dk = ks_diff_1000(zb, z2);
            ks_sum += dk; ks_sumsq += (double)dk * dk;
            if (dk < ks_min) ks_min = dk;
            if (dk > ks_max) ks_max = dk;
            pos_ks[p]  += dk;
            pos_b16[p] += dem_bit_khac_nhau(sb[EVAL_INIT_ROUNDS].B, s2[EVAL_INIT_ROUNDS].B, 32);
            n++;
        }
    }

    if (target == EVAL_FLIP_KEY)
        printf("\n--- Thi nghiem 1b: %s, thong ke %d cap (key,IV) ngau nhien x %d vi tri bit = %ld lan thu ---\n",
               name_of(kind), trials, nb, (long)n);
    else
        printf("\n--- Thi nghiem 1c (dao bit IV): %s, thong ke %d cap (key,IV) ngau nhien x %d vi tri bit IV = %ld lan thu ---\n",
               name_of(kind), trials, nb, (long)n);
    printf("  Vong | TB khac (/1024) | do lech chuan |  min |  max |  TB %%  | TB khac M (/64)\n");
    printf("  -----+-----------------+---------------+------+------+--------+----------------\n");
    if (csv_rounds && ftell(csv_rounds) == 0) fprintf(csv_rounds, "kind,round,mean_B,sd_B,min_B,max_B,pct_B,mean_M,pct_M\n");
    for (r = 0; r < R; r++) {
        double mean = sum[r] / n, sd = sqrt(sumsq[r] / n - mean * mean), mM = sumM[r] / n;
        printf("  %4d | %15.2f | %13.2f | %4d | %4d | %6.2f | %14.2f\n", r, mean, sd, mn[r], mx[r], 100.0 * mean / 1024.0, mM);
        if (csv_rounds) fprintf(csv_rounds, "%d,%d,%.4f,%.4f,%d,%d,%.4f,%.4f,%.4f\n",
                                nb, r, mean, sd, mn[r], mx[r], 100.0 * mean / 1024.0, mM, 100.0 * mM / 64.0);
    }
    {
        double mean = ks_sum / n, sd = sqrt(ks_sumsq / n - mean * mean);
        for (p = 0; p < nb; p++) {
            double a = pos_ks[p] / trials, b = pos_b16[p] / trials;
            if (a < pmin_ks) pmin_ks = a;
            if (a > pmax_ks) pmax_ks = a;
            if (b < pmin_b) pmin_b = b;
            if (b > pmax_b) pmax_b = b;
        }
        printf("  Keystream %d bit dau: TB khac = %.2f (%.2f%%), do lech chuan = %.2f (ly thuyet ngau nhien: %.2f), min = %d, max = %d\n",
               KS_COMPARE, mean, 100.0 * mean / KS_COMPARE, sd, sqrt(KS_COMPARE * 0.25), ks_min, ks_max);
        printf("  Theo TUNG vi tri bit cua %s: TB khac keystream nam trong [%.1f, %.1f]; TB khac B sau vong 16 trong [%.1f, %.1f]\n",
               doi, pmin_ks, pmax_ks, pmin_b, pmax_b);
        {   /* tieu chi dat / khong dat */
            double pct16 = 100.0 * (sum[EVAL_INIT_ROUNDS] / n) / 1024.0, pct9 = 100.0 * (sum[9] / n) / 1024.0;
            double sd_th = sqrt(KS_COMPARE * 0.25), sd_mean = sd_th / sqrt((double)trials);
            printf("  Tieu chi (%s, dao 1 bit %s):\n", name_of(kind), doi);
            fails += tieu_chi(fabs(pct9 - 50.0) <= 1.0, "da bao hoa ~50%% khi toi vong 9: %.2f%% (cho phep 50%% +- 1%%)", pct9);
            fails += tieu_chi(fabs(pct16 - 50.0) <= 1.0, "B sau vong 16 khac nhau %.2f%% (cho phep 50%% +- 1%%)", pct16);
            fails += tieu_chi(fabs(100.0 * mean / KS_COMPARE - 50.0) <= 1.0, "keystream %d bit dau khac nhau %.2f%% (cho phep 50%% +- 1%%)", KS_COMPARE, 100.0 * mean / KS_COMPARE);
            fails += tieu_chi(sd >= 0.9 * sd_th && sd <= 1.1 * sd_th, "do lech chuan keystream %.2f gan ly thuyet %.2f (+-10%%)", sd, sd_th);
            fails += tieu_chi(pmin_ks >= KS_COMPARE / 2.0 - 5.0 * sd_mean && pmax_ks <= KS_COMPARE / 2.0 + 5.0 * sd_mean,
                              "moi vi tri bit deu trong 500 +- %.1f (5 do lech chuan cua trung binh)", 5.0 * sd_mean);
        }
        if (csv_summary) {
            if (ftell(csv_summary) == 0) fprintf(csv_summary, "kind,metric,value\n");
            fprintf(csv_summary, "%d,keystream_bits_compared,%d\n", nb, KS_COMPARE);
            fprintf(csv_summary, "%d,keystream_mean_diff,%.4f\n", nb, mean);
            fprintf(csv_summary, "%d,keystream_pct_diff,%.4f\n", nb, 100.0 * mean / KS_COMPARE);
            fprintf(csv_summary, "%d,keystream_sd,%.4f\n", nb, sd);
            fprintf(csv_summary, "%d,keystream_sd_theory,%.4f\n", nb, sqrt(KS_COMPARE * 0.25));
            fprintf(csv_summary, "%d,keystream_min,%d\n", nb, ks_min);
            fprintf(csv_summary, "%d,keystream_max,%d\n", nb, ks_max);
            fprintf(csv_summary, "%d,position_mean_min,%.4f\n", nb, pmin_ks);
            fprintf(csv_summary, "%d,position_mean_max,%.4f\n", nb, pmax_ks);
            fprintf(csv_summary, "%d,trials,%d\n", nb, trials);
        }
    }
    return fails;
}

/* ====================================================================
 * 6. HAM THONG KE: p-value cua Monobit va Chi-binh-phuong
 * ================================================================== */
double eval_erfc_p_monobit(unsigned long long ones, unsigned long long nbits)
{
    double S = 2.0 * (double)ones - (double)nbits;      /* tong (+1 cho bit 1, -1 cho bit 0) */
    double s_obs = fabs(S) / sqrt((double)nbits);
    return erfc(s_obs / sqrt(2.0));
}

/* Ham gamma khong hoan chinh (Numerical Recipes): Q(a,x) = 1 - P(a,x) */
static double igam_series(double a, double x)
{
    double ap = a, del = 1.0 / a, sum = del;
    int n;
    for (n = 0; n < 2000; n++) {
        ap += 1.0; del *= x / ap; sum += del;
        if (fabs(del) < fabs(sum) * 1e-16) break;
    }
    return sum * exp(-x + a * log(x) - lgamma(a));
}
static double igam_cf(double a, double x)
{
    double b = x + 1.0 - a, c = 1e300, d = 1.0 / b, h = d, an, del;
    int i;
    for (i = 1; i < 2000; i++) {
        an = -i * (i - a); b += 2.0;
        d = an * d + b; if (fabs(d) < 1e-300) d = 1e-300;
        c = b + an / c; if (fabs(c) < 1e-300) c = 1e-300;
        d = 1.0 / d; del = d * c; h *= del;
        if (fabs(del - 1.0) < 1e-16) break;
    }
    return exp(-x + a * log(x) - lgamma(a)) * h;
}
double eval_chi2_pvalue(double chi2, int dof)
{
    double a = dof / 2.0, x = chi2 / 2.0;
    if (x <= 0) return 1.0;
    return (x < a + 1.0) ? 1.0 - igam_series(a, x) : igam_cf(a, x);
}

/* ====================================================================
 * 7. THI NGHIEM 2 - TINH NGAU NHIEN CO BAN CUA KEYSTREAM
 * ================================================================== */
#define ONE_MIB (1024UL * 1024UL)

typedef struct {
    unsigned long long ones, nbits, nbytes;
    unsigned long long counts[256];
} stream_stats;

/* Sinh `nbytes` byte keystream cua (key,iv) bang code cua nhom va thong ke tai cho
 * (khong luu keystream). Byte = 8 bit cao->thap cua tung nhip 64 bit. */
static void stream_collect(int kind, const uint32_t *key, const uint32_t *iv, size_t nbytes, stream_stats *st)
{
    Dragon_Ctx W;
    uint64_t z;
    size_t blocks = nbytes / 8, b;
    int k;
    memset(st, 0, sizeof *st);
    khoi_tao_ctx(kind, key, iv, &W);
    for (b = 0; b < blocks; b++) {
        lay_nhip_keystream(&W, &z);
        for (k = 0; k < 8; k++) {
            unsigned by = (unsigned)((z >> (56 - 8 * k)) & 0xFFu);
            st->counts[by]++;
            st->ones += (unsigned long long)dem_bit_1(by);
        }
    }
    st->nbytes = blocks * 8;
    st->nbits = st->nbytes * 8;
}

static double chi2_of(const stream_stats *st)
{
    double e = (double)st->nbytes / 256.0, x = 0;
    int i;
    for (i = 0; i < 256; i++) {
        double d = (double)st->counts[i] - e;
        x += d * d / e;
    }
    return x;
}

int eval_exp2(int num_keys, FILE *csv_bytes, FILE *csv_many)
{
    static const uint32_t K128[4] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u };
    stream_stats st;
    double e, sigma, chi2, p_mono, p_chi;
    int i, over3 = 0, imin = 0, imax = 0, k;
    int fail_mono = 0, fail_chi = 0;
    double min_pm = 1, min_pc = 1, sum_pm = 0, sum_pc = 0;
    uint32_t key[4], iv[4];

    stream_collect(EVAL_KIND_128, K128, K128, ONE_MIB, &st);
    e = (double)st.nbytes / 256.0;
    sigma = sqrt((double)st.nbytes * (1.0 / 256.0) * (255.0 / 256.0));
    chi2 = chi2_of(&st);
    p_mono = eval_erfc_p_monobit(st.ones, st.nbits);
    p_chi = eval_chi2_pvalue(chi2, 255);

    printf("\n--- Thi nghiem 2a: 1 MiB keystream cua Dragon-128 (key = IV = vector eSTREAM so 1) ---\n");
    /* In bang %lu/%ld (khong dung %llu/%lld) de chay dung ca voi msvcrt.dll cu cua Windows; cac so deu < 2^31 */
    printf("  So bit: %lu   bit 1: %lu (%.4f%%)   bit 0: %lu (%.4f%%)\n",
           (unsigned long)st.nbits, (unsigned long)st.ones, 100.0 * st.ones / st.nbits,
           (unsigned long)(st.nbits - st.ones), 100.0 * (st.nbits - st.ones) / st.nbits);
    printf("  Lech so voi ky vong 50%%: %+ld bit (%.2f do lech chuan; 1 do lech chuan = %.1f bit)\n",
           (long)st.ones - (long)(st.nbits / 2),
           ((double)st.ones - st.nbits / 2.0) / (sqrt((double)st.nbits) / 2.0), sqrt((double)st.nbits) / 2.0);
    printf("  Monobit (NIST): p-value = %.4f   -> %s (nguong 0.01)\n", p_mono, p_mono >= 0.01 ? "DAT" : "KHONG DAT");

    if (csv_bytes) fprintf(csv_bytes, "byte_dec,byte_hex,count,expected,deviation,z_score\n");
    for (i = 0; i < 256; i++) {
        double dev = (double)st.counts[i] - e;
        if (st.counts[i] < st.counts[imin]) imin = i;
        if (st.counts[i] > st.counts[imax]) imax = i;
        if (fabs(dev) > 3.0 * sigma) over3++;
        if (csv_bytes) fprintf(csv_bytes, "%d,%02X,%lu,%.1f,%.1f,%.3f\n", i, i, (unsigned long)st.counts[i], e, dev, dev / sigma);
    }
    printf("  Tan suat 256 gia tri byte: ky vong moi gia tri = %.0f lan, do lech chuan = %.1f\n", e, sigma);
    printf("    it nhat : 0x%02X xuat hien %lu lan (%+.2f sigma)\n", imin, (unsigned long)st.counts[imin], ((double)st.counts[imin] - e) / sigma);
    printf("    nhieu nhat: 0x%02X xuat hien %lu lan (%+.2f sigma)\n", imax, (unsigned long)st.counts[imax], ((double)st.counts[imax] - e) / sigma);
    printf("    so byte lech > 3 sigma: %d / 256 (ky vong ngau nhien ~ %.1f)\n", over3, 256 * 0.0027);
    printf("  Chi-binh-phuong (255 bac tu do): chi2 = %.2f (ky vong ~255, do lech chuan ~22.6)   p-value = %.4f   -> %s\n",
           chi2, p_chi, p_chi >= 0.01 ? "DAT" : "KHONG DAT");

    /* Lap lai voi nhieu khoa ngau nhien: p-value cua mot bo sinh tot phai "rai deu" trong [0,1] */
    printf("\n--- Thi nghiem 2b: lap lai voi %d khoa ngau nhien, moi khoa 1 MiB ---\n", num_keys);
    if (csv_many) fprintf(csv_many, "key_index,ones_ratio,monobit_p,chi2,chi2_p\n");
    rng_seed(777);
    for (k = 0; k < num_keys; k++) {
        double pm, pc, c2;
        rng_words32(key, 2); rng_words32(iv, 2);       /* 2 so 64 bit = 4 tu 32 bit moi loai (nhu ban truoc) */
        stream_collect(EVAL_KIND_128, key, iv, ONE_MIB, &st);
        pm = eval_erfc_p_monobit(st.ones, st.nbits);
        c2 = chi2_of(&st);
        pc = eval_chi2_pvalue(c2, 255);
        fail_mono += pm < 0.01; fail_chi += pc < 0.01;
        if (pm < min_pm) min_pm = pm;
        if (pc < min_pc) min_pc = pc;
        sum_pm += pm; sum_pc += pc;
        if (csv_many) fprintf(csv_many, "%d,%.6f,%.6f,%.3f,%.6f\n", k, (double)st.ones / st.nbits, pm, c2, pc);
    }
    printf("  Monobit        : %d / %d khoa khong dat (p < 0.01); p nho nhat = %.4f; p trung binh = %.3f\n",
           fail_mono, num_keys, min_pm, sum_pm / num_keys);
    printf("  Chi-binh-phuong: %d / %d khoa khong dat (p < 0.01); p nho nhat = %.4f; p trung binh = %.3f\n",
           fail_chi, num_keys, min_pc, sum_pc / num_keys);
    printf("  Ky vong cua bo sinh ngau nhien ly tuong: ~%.1f khoa khong dat moi phep thu, p trung binh ~ 0.5\n", num_keys * 0.01);
    {   /* tieu chi dat / khong dat */
        int limit = (int)ceil(num_keys * 0.01 + 3.0 * sqrt(num_keys * 0.01 * 0.99)), fails = 0;
        printf("  Tieu chi thi nghiem 2 (muc y nghia 0.01):\n");
        fails += tieu_chi(p_mono >= 0.01, "2a Monobit 1 MiB: p-value = %.4f >= 0.01", p_mono);
        fails += tieu_chi(p_chi >= 0.01,  "2a Chi-binh-phuong 1 MiB: p-value = %.4f >= 0.01", p_chi);
        fails += tieu_chi(fail_mono <= limit, "2b Monobit: %d / %d khoa p < 0.01 (cho phep toi da %d)", fail_mono, num_keys, limit);
        fails += tieu_chi(fail_chi <= limit,  "2b Chi-binh-phuong: %d / %d khoa p < 0.01 (cho phep toi da %d)", fail_chi, num_keys, limit);
        return fails;
    }
}

/* ====================================================================
 * 8. THI NGHIEM 3 - TAN CONG DUNG LAI IV
 * ================================================================== */
static void print_hex_line(const char *label, const uint8_t *d, size_t n)
{
    size_t i;
    printf("  %-26s", label);
    for (i = 0; i < n; i++) printf("%02X%s", d[i], ((i + 1) % 16 == 0 && i + 1 < n) ? "\n  " "                          " : " ");
    printf("\n");
}
static void print_text(const char *label, const uint8_t *d, size_t n)
{
    size_t i;
    printf("  %-26s\"", label);
    for (i = 0; i < n; i++) putchar((d[i] >= 32 && d[i] < 127) ? d[i] : '.');
    printf("\"\n");
}

int eval_exp3(void)
{
    static const uint32_t KW[4] = { 0x00001111u, 0x22223333u, 0x44445555u, 0x66667777u };
    static const char P1S[] = "TAI KHOAN: 0123456789 - MAT KHAU: Dragon@2026";
    static const char P2S[] = "DIA CHI: 12 NGUYEN TRAI, HA NOI - VIET NAM!!!";   /* cung do dai voi P1 (45 ky tu) */
    enum { MAXN = 128 };
    size_t n1 = strlen(P1S), n2 = strlen(P2S), n = n1 < n2 ? n1 : n2, i;
    uint8_t p1[MAXN], p2[MAXN], c1[MAXN], c2[MAXN], xc[MAXN], xp[MAXN], rec[MAXN], c2b[MAXN], xb[MAXN];
    uint8_t key[16], iv[16], iv2[16];
    const char *crib = "TAI KHOAN: ";           /* ke tan cong doan duoc dau van ban 1 (dinh dang quen thuoc) */
    size_t cl = strlen(crib);
    size_t match = 0, match_other = 0;
    int err = 0, rec_ok = 0, crib_ok = 0, fails = 0;

    memcpy(p1, P1S, n); memcpy(p2, P2S, n);
    words_to_bytes(KW, 4, key);                 /* key = iv = 00 00 11 11 22 22 ... (16 byte) */
    memcpy(iv, key, 16);
    memcpy(iv2, iv, 16); iv2[15] ^= 1;          /* IV khac dung 1 bit (bit cuoi cung) */

    err |= dragon_xcrypt_buffer(key, iv,  128, p1, c1,  n);   /* C1 = P1 xor KS */
    err |= dragon_xcrypt_buffer(key, iv,  128, p2, c2,  n);   /* C2 = P2 xor KS (CUNG key, CUNG IV) */
    err |= dragon_xcrypt_buffer(key, iv2, 128, p2, c2b, n);   /* doi chung: IV khac 1 bit */
    if (err) {
        printf("\n--- Thi nghiem 3: dragon_xcrypt_buffer tra ve loi (%d). Kiem tra dragon_cipher.c cua nhom. ---\n", err);
        return 1;
    }
    for (i = 0; i < n; i++) { xc[i] = c1[i] ^ c2[i]; xp[i] = p1[i] ^ p2[i]; if (xc[i] == xp[i]) match++; }

    printf("\n--- Thi nghiem 3: dung lai IV (IV reuse) voi Dragon-128 ---\n");
    printf("  Cung (Key, IV) ma hoa hai ban ro khac nhau, moi ban %u byte. Ke tan cong chi thay C1 va C2.\n", (unsigned)n);
    print_text("P1 (ban ro 1):", p1, n);
    print_text("P2 (ban ro 2):", p2, n);
    print_hex_line("C1 = P1 xor KS:", c1, n);
    print_hex_line("C2 = P2 xor KS:", c2, n);
    print_hex_line("C1 xor C2:", xc, n);
    print_hex_line("P1 xor P2:", xp, n);
    printf("  => C1 xor C2 trung P1 xor P2 o %u / %u byte: keystream bi TRIET TIEU.\n", (unsigned)match, (unsigned)n);

    printf("\n  Tan cong 1 - biet toan bo P1 (known-plaintext): P2 = C1 xor C2 xor P1\n");
    for (i = 0; i < n; i++) rec[i] = xc[i] ^ p1[i];
    print_text("P2 khoi phuc duoc:", rec, n);
    rec_ok = (memcmp(rec, p2, n) == 0);
    printf("  Khoi phuc %s\n", rec_ok ? "DUNG 100%" : "SAI");

    printf("\n  Tan cong 2 - chi doan duoc %u ky tu dau cua P1 (crib): \"%s\"\n", (unsigned)cl, crib);
    for (i = 0; i < cl; i++) rec[i] = xc[i] ^ (uint8_t)crib[i];
    crib_ok = (memcmp(rec, P2S, cl) == 0);
    printf("  Lo ra %u ky tu dau cua P2:  \"", (unsigned)cl);
    for (i = 0; i < cl; i++) putchar((rec[i] >= 32 && rec[i] < 127) ? rec[i] : '.');
    printf("\"  (thuc te: \"");
    for (i = 0; i < cl; i++) putchar(P2S[i]);
    printf("\")\n");

    /* doi chung: doi 1 bit cua IV -> ket qua phai hoan toan khac */
    for (i = 0; i < n; i++) { xb[i] = c1[i] ^ c2b[i]; if (xb[i] == xp[i]) match_other++; }
    printf("\n  Doi chung - dung IV KHAC (chi khac 1 bit): C1 xor C2' trung P1 xor P2 o %u / %u byte\n",
           (unsigned)match_other, (unsigned)n);
    printf("  (ngau nhien thuan tuy chi trung ~%.1f byte) -> khong lo gi, vi keystream khac nhau.\n", n / 256.0);
    printf("  Ket luan: moi cap (Key, IV) chi duoc dung CHO MOT thong diep.\n");
    printf("  Tieu chi thi nghiem 3:\n");
    fails += tieu_chi(match == n, "C1 xor C2 trung P1 xor P2 o %u / %u byte (phai la tat ca)", (unsigned)match, (unsigned)n);
    fails += tieu_chi(rec_ok, "biet P1 thi khoi phuc dung 100%% P2");
    fails += tieu_chi(crib_ok, "chi doan %u ky tu dau cua P1 van lo dung %u ky tu dau cua P2", (unsigned)cl, (unsigned)cl);
    fails += tieu_chi(match_other <= 3, "doi 1 bit IV: chi con trung %u / %u byte (ngau nhien ~%.1f, cho phep toi da 3)", (unsigned)match_other, (unsigned)n, n / 256.0);
    return fails;
}

/* ====================================================================
 * 9. CHUONG TRINH CHINH (bo qua neu bien dich voi -DCRYPTO_EVAL_NO_MAIN)
 * ================================================================== */
#ifndef CRYPTO_EVAL_NO_MAIN
static void usage(const char *prog)
{
    printf("Cach dung: %s [1|2|3|all] [-q] [-t so_cap_khoa] [-k so_khoa] [-o thu_muc_csv] [-h]\n", prog);
    printf("  1: avalanche (doi bit key va bit IV)   2: ngau nhien (monobit, tan suat byte)   3: dung lai IV   all: ca ba (mac dinh)\n");
    printf("  -q: chay nhanh (20 cap khoa, 10 khoa)   -t: so cap (key,IV) cua thi nghiem 1 (mac dinh 300)\n");
    printf("  -k: so khoa ngau nhien cua thi nghiem 2b (mac dinh 100)   -o: thu muc ghi cac file .csv (tu tao neu chua co; mac dinh: thu muc hien tai)\n");
    printf("Ma thoat: 0 = dat het; 2 = tu kiem tra that bai (code Dragon sai); 3 = co tieu chi khong dat; 1 = sai tham so\n");
}

static int doc_so(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (*s == '\0' || *end != '\0' || v < 1 || v > 100000) return 0;
    *out = (int)v;
    return 1;
}

int main(int argc, char **argv)
{
    int mode = 0, i, trials = 300, nkeys = 100, bad = 0;
    const char *outdir = ".";
    FILE *f1, *f2, *f3, *f4, *f5, *f6, *f7;
    clock_t t0;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-q")) { trials = 20; nkeys = 10; }
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) { if (!doc_so(argv[++i], &trials)) { usage(argv[0]); return 1; } }
        else if (!strcmp(argv[i], "-k") && i + 1 < argc) { if (!doc_so(argv[++i], &nkeys))  { usage(argv[0]); return 1; } }
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) outdir = argv[++i];
        else if (!strcmp(argv[i], "1")) mode = 1;
        else if (!strcmp(argv[i], "2")) mode = 2;
        else if (!strcmp(argv[i], "3")) mode = 3;
        else if (!strcmp(argv[i], "all")) mode = 0;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else { usage(argv[0]); return 1; }
    }
    ensure_dir(outdir);

    printf("=== Kiem tra truoc khi chay: ban sao khoi tao == code cua nhom == vector eSTREAM; ham thong ke dung ===\n");
    if (eval_selfcheck() != 0) {
        printf("\nTU KIEM TRA THAT BAI: khong chay thi nghiem. Sua code truoc.\n");
        return 2;
    }

    if (mode == 0 || mode == 1) {
        t0 = clock();
        f1 = open_csv(outdir, "avalanche_single.csv");
        f2 = open_csv(outdir, "avalanche_rounds.csv");
        f3 = open_csv(outdir, "avalanche_summary.csv");
        f6 = open_csv(outdir, "avalanche_iv_rounds.csv");
        f7 = open_csv(outdir, "avalanche_iv_summary.csv");
        eval_exp1_single(EVAL_KIND_128, f1);
        eval_exp1_single(EVAL_KIND_256, f1);
        bad += eval_exp1_stats(EVAL_KIND_128, EVAL_FLIP_KEY, trials, f2, f3);
        bad += eval_exp1_stats(EVAL_KIND_256, EVAL_FLIP_KEY, trials, f2, f3);
        bad += eval_exp1_stats(EVAL_KIND_128, EVAL_FLIP_IV,  trials, f6, f7);
        bad += eval_exp1_stats(EVAL_KIND_256, EVAL_FLIP_IV,  trials, f6, f7);
        printf("  (thi nghiem 1 mat %.1f s)\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
        if (f1) fclose(f1);
        if (f2) fclose(f2);
        if (f3) fclose(f3);
        if (f6) fclose(f6);
        if (f7) fclose(f7);
    }
    if (mode == 0 || mode == 2) {
        t0 = clock();
        f4 = open_csv(outdir, "byte_frequency.csv");
        f5 = open_csv(outdir, "randomness_many_keys.csv");
        bad += eval_exp2(nkeys, f4, f5);
        printf("  (thi nghiem 2 mat %.1f s)\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
        if (f4) fclose(f4);
        if (f5) fclose(f5);
    }
    if (mode == 0 || mode == 3) bad += eval_exp3();

    if (mode == 0 || mode == 1 || mode == 2)
        printf("\nCac file .csv da ghi vao thu muc: %s\n", outdir);
    printf("\n=== KET LUAN: %s (%d tieu chi khong dat) ===\n", bad ? "CO TIEU CHI KHONG DAT" : "TAT CA TIEU CHI DAT", bad);
    return bad ? 3 : 0;
}
#endif