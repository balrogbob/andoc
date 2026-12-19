/* Large stack frames and deep expressions: locals larger than 4 KiB and
 * 64 KiB (offsets that need large immediates), 200 local variables, deeply
 * nested expressions (deep push stacks in the code generator), and wide
 * sums. */
#include "test.h"

static long sum_bytes(const unsigned char *p, unsigned long n) {
    unsigned long i;
    long s = 0;
    for (i = 0; i < n; i++) s += p[i];
    return s;
}

static int sum_frame_200(void) {
    int total;
    int v0 = 0 * 3 - 0;
    int v1 = 1 * 3 - 1;
    int v2 = 2 * 3 - 2;
    int v3 = 3 * 3 - 3;
    int v4 = 4 * 3 - 4;
    int v5 = 5 * 3 - 5;
    int v6 = 6 * 3 - 6;
    int v7 = 7 * 3 - 0;
    int v8 = 8 * 3 - 1;
    int v9 = 9 * 3 - 2;
    int v10 = 10 * 3 - 3;
    int v11 = 11 * 3 - 4;
    int v12 = 12 * 3 - 5;
    int v13 = 13 * 3 - 6;
    int v14 = 14 * 3 - 0;
    int v15 = 15 * 3 - 1;
    int v16 = 16 * 3 - 2;
    int v17 = 17 * 3 - 3;
    int v18 = 18 * 3 - 4;
    int v19 = 19 * 3 - 5;
    int v20 = 20 * 3 - 6;
    int v21 = 21 * 3 - 0;
    int v22 = 22 * 3 - 1;
    int v23 = 23 * 3 - 2;
    int v24 = 24 * 3 - 3;
    int v25 = 25 * 3 - 4;
    int v26 = 26 * 3 - 5;
    int v27 = 27 * 3 - 6;
    int v28 = 28 * 3 - 0;
    int v29 = 29 * 3 - 1;
    int v30 = 30 * 3 - 2;
    int v31 = 31 * 3 - 3;
    int v32 = 32 * 3 - 4;
    int v33 = 33 * 3 - 5;
    int v34 = 34 * 3 - 6;
    int v35 = 35 * 3 - 0;
    int v36 = 36 * 3 - 1;
    int v37 = 37 * 3 - 2;
    int v38 = 38 * 3 - 3;
    int v39 = 39 * 3 - 4;
    int v40 = 40 * 3 - 5;
    int v41 = 41 * 3 - 6;
    int v42 = 42 * 3 - 0;
    int v43 = 43 * 3 - 1;
    int v44 = 44 * 3 - 2;
    int v45 = 45 * 3 - 3;
    int v46 = 46 * 3 - 4;
    int v47 = 47 * 3 - 5;
    int v48 = 48 * 3 - 6;
    int v49 = 49 * 3 - 0;
    int v50 = 50 * 3 - 1;
    int v51 = 51 * 3 - 2;
    int v52 = 52 * 3 - 3;
    int v53 = 53 * 3 - 4;
    int v54 = 54 * 3 - 5;
    int v55 = 55 * 3 - 6;
    int v56 = 56 * 3 - 0;
    int v57 = 57 * 3 - 1;
    int v58 = 58 * 3 - 2;
    int v59 = 59 * 3 - 3;
    int v60 = 60 * 3 - 4;
    int v61 = 61 * 3 - 5;
    int v62 = 62 * 3 - 6;
    int v63 = 63 * 3 - 0;
    int v64 = 64 * 3 - 1;
    int v65 = 65 * 3 - 2;
    int v66 = 66 * 3 - 3;
    int v67 = 67 * 3 - 4;
    int v68 = 68 * 3 - 5;
    int v69 = 69 * 3 - 6;
    int v70 = 70 * 3 - 0;
    int v71 = 71 * 3 - 1;
    int v72 = 72 * 3 - 2;
    int v73 = 73 * 3 - 3;
    int v74 = 74 * 3 - 4;
    int v75 = 75 * 3 - 5;
    int v76 = 76 * 3 - 6;
    int v77 = 77 * 3 - 0;
    int v78 = 78 * 3 - 1;
    int v79 = 79 * 3 - 2;
    int v80 = 80 * 3 - 3;
    int v81 = 81 * 3 - 4;
    int v82 = 82 * 3 - 5;
    int v83 = 83 * 3 - 6;
    int v84 = 84 * 3 - 0;
    int v85 = 85 * 3 - 1;
    int v86 = 86 * 3 - 2;
    int v87 = 87 * 3 - 3;
    int v88 = 88 * 3 - 4;
    int v89 = 89 * 3 - 5;
    int v90 = 90 * 3 - 6;
    int v91 = 91 * 3 - 0;
    int v92 = 92 * 3 - 1;
    int v93 = 93 * 3 - 2;
    int v94 = 94 * 3 - 3;
    int v95 = 95 * 3 - 4;
    int v96 = 96 * 3 - 5;
    int v97 = 97 * 3 - 6;
    int v98 = 98 * 3 - 0;
    int v99 = 99 * 3 - 1;
    int v100 = 100 * 3 - 2;
    int v101 = 101 * 3 - 3;
    int v102 = 102 * 3 - 4;
    int v103 = 103 * 3 - 5;
    int v104 = 104 * 3 - 6;
    int v105 = 105 * 3 - 0;
    int v106 = 106 * 3 - 1;
    int v107 = 107 * 3 - 2;
    int v108 = 108 * 3 - 3;
    int v109 = 109 * 3 - 4;
    int v110 = 110 * 3 - 5;
    int v111 = 111 * 3 - 6;
    int v112 = 112 * 3 - 0;
    int v113 = 113 * 3 - 1;
    int v114 = 114 * 3 - 2;
    int v115 = 115 * 3 - 3;
    int v116 = 116 * 3 - 4;
    int v117 = 117 * 3 - 5;
    int v118 = 118 * 3 - 6;
    int v119 = 119 * 3 - 0;
    int v120 = 120 * 3 - 1;
    int v121 = 121 * 3 - 2;
    int v122 = 122 * 3 - 3;
    int v123 = 123 * 3 - 4;
    int v124 = 124 * 3 - 5;
    int v125 = 125 * 3 - 6;
    int v126 = 126 * 3 - 0;
    int v127 = 127 * 3 - 1;
    int v128 = 128 * 3 - 2;
    int v129 = 129 * 3 - 3;
    int v130 = 130 * 3 - 4;
    int v131 = 131 * 3 - 5;
    int v132 = 132 * 3 - 6;
    int v133 = 133 * 3 - 0;
    int v134 = 134 * 3 - 1;
    int v135 = 135 * 3 - 2;
    int v136 = 136 * 3 - 3;
    int v137 = 137 * 3 - 4;
    int v138 = 138 * 3 - 5;
    int v139 = 139 * 3 - 6;
    int v140 = 140 * 3 - 0;
    int v141 = 141 * 3 - 1;
    int v142 = 142 * 3 - 2;
    int v143 = 143 * 3 - 3;
    int v144 = 144 * 3 - 4;
    int v145 = 145 * 3 - 5;
    int v146 = 146 * 3 - 6;
    int v147 = 147 * 3 - 0;
    int v148 = 148 * 3 - 1;
    int v149 = 149 * 3 - 2;
    int v150 = 150 * 3 - 3;
    int v151 = 151 * 3 - 4;
    int v152 = 152 * 3 - 5;
    int v153 = 153 * 3 - 6;
    int v154 = 154 * 3 - 0;
    int v155 = 155 * 3 - 1;
    int v156 = 156 * 3 - 2;
    int v157 = 157 * 3 - 3;
    int v158 = 158 * 3 - 4;
    int v159 = 159 * 3 - 5;
    int v160 = 160 * 3 - 6;
    int v161 = 161 * 3 - 0;
    int v162 = 162 * 3 - 1;
    int v163 = 163 * 3 - 2;
    int v164 = 164 * 3 - 3;
    int v165 = 165 * 3 - 4;
    int v166 = 166 * 3 - 5;
    int v167 = 167 * 3 - 6;
    int v168 = 168 * 3 - 0;
    int v169 = 169 * 3 - 1;
    int v170 = 170 * 3 - 2;
    int v171 = 171 * 3 - 3;
    int v172 = 172 * 3 - 4;
    int v173 = 173 * 3 - 5;
    int v174 = 174 * 3 - 6;
    int v175 = 175 * 3 - 0;
    int v176 = 176 * 3 - 1;
    int v177 = 177 * 3 - 2;
    int v178 = 178 * 3 - 3;
    int v179 = 179 * 3 - 4;
    int v180 = 180 * 3 - 5;
    int v181 = 181 * 3 - 6;
    int v182 = 182 * 3 - 0;
    int v183 = 183 * 3 - 1;
    int v184 = 184 * 3 - 2;
    int v185 = 185 * 3 - 3;
    int v186 = 186 * 3 - 4;
    int v187 = 187 * 3 - 5;
    int v188 = 188 * 3 - 6;
    int v189 = 189 * 3 - 0;
    int v190 = 190 * 3 - 1;
    int v191 = 191 * 3 - 2;
    int v192 = 192 * 3 - 3;
    int v193 = 193 * 3 - 4;
    int v194 = 194 * 3 - 5;
    int v195 = 195 * 3 - 6;
    int v196 = 196 * 3 - 0;
    int v197 = 197 * 3 - 1;
    int v198 = 198 * 3 - 2;
    int v199 = 199 * 3 - 3;
    total = v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15 + v16 + v17 + v18 + v19 + v20 + v21 + v22 + v23 + v24 + v25 + v26 + v27 + v28 + v29 + v30 + v31 + v32 + v33 + v34 + v35 + v36 + v37 + v38 + v39 + v40 + v41 + v42 + v43 + v44 + v45 + v46 + v47 + v48 + v49 + v50 + v51 + v52 + v53 + v54 + v55 + v56 + v57 + v58 + v59 + v60 + v61 + v62 + v63 + v64 + v65 + v66 + v67 + v68 + v69 + v70 + v71 + v72 + v73 + v74 + v75 + v76 + v77 + v78 + v79 + v80 + v81 + v82 + v83 + v84 + v85 + v86 + v87 + v88 + v89 + v90 + v91 + v92 + v93 + v94 + v95 + v96 + v97 + v98 + v99 + v100 + v101 + v102 + v103 + v104 + v105 + v106 + v107 + v108 + v109 + v110 + v111 + v112 + v113 + v114 + v115 + v116 + v117 + v118 + v119 + v120 + v121 + v122 + v123 + v124 + v125 + v126 + v127 + v128 + v129 + v130 + v131 + v132 + v133 + v134 + v135 + v136 + v137 + v138 + v139 + v140 + v141 + v142 + v143 + v144 + v145 + v146 + v147 + v148 + v149 + v150 + v151 + v152 + v153 + v154 + v155 + v156 + v157 + v158 + v159 + v160 + v161 + v162 + v163 + v164 + v165 + v166 + v167 + v168 + v169 + v170 + v171 + v172 + v173 + v174 + v175 + v176 + v177 + v178 + v179 + v180 + v181 + v182 + v183 + v184 + v185 + v186 + v187 + v188 + v189 + v190 + v191 + v192 + v193 + v194 + v195 + v196 + v197 + v198 + v199;
    return total;
}

static long deep_nest(void) {
    return ((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((((1 + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5) + 1) + 2) + 3) + 4) + 5);
}

static long wide_sum(void) {
    return 0 + 1 + 2 + 3 + 4 + 5 + 6 + 7 + 8 + 9 + 10 + 11 + 12 + 13 + 14 + 15 + 16 + 17 + 18 + 19 + 20 + 21 + 22 + 23 + 24 + 25 + 26 + 27 + 28 + 29 + 30 + 31 + 32 + 33 + 34 + 35 + 36 + 37 + 38 + 39 + 40 + 41 + 42 + 43 + 44 + 45 + 46 + 47 + 48 + 49 + 50 + 51 + 52 + 53 + 54 + 55 + 56 + 57 + 58 + 59 + 60 + 61 + 62 + 63 + 64 + 65 + 66 + 67 + 68 + 69 + 70 + 71 + 72 + 73 + 74 + 75 + 76 + 77 + 78 + 79 + 80 + 81 + 82 + 83 + 84 + 85 + 86 + 87 + 88 + 89 + 90 + 91 + 92 + 93 + 94 + 95 + 96 + 97 + 98 + 99 + 100 + 101 + 102 + 103 + 104 + 105 + 106 + 107 + 108 + 109 + 110 + 111 + 112 + 113 + 114 + 115 + 116 + 117 + 118 + 119 + 120 + 121 + 122 + 123 + 124 + 125 + 126 + 127 + 128 + 129 + 130 + 131 + 132 + 133 + 134 + 135 + 136 + 137 + 138 + 139 + 140 + 141 + 142 + 143 + 144 + 145 + 146 + 147 + 148 + 149 + 150 + 151 + 152 + 153 + 154 + 155 + 156 + 157 + 158 + 159 + 160 + 161 + 162 + 163 + 164 + 165 + 166 + 167 + 168 + 169 + 170 + 171 + 172 + 173 + 174 + 175 + 176 + 177 + 178 + 179 + 180 + 181 + 182 + 183 + 184 + 185 + 186 + 187 + 188 + 189 + 190 + 191 + 192 + 193 + 194 + 195 + 196 + 197 + 198 + 199 + 200 + 201 + 202 + 203 + 204 + 205 + 206 + 207 + 208 + 209 + 210 + 211 + 212 + 213 + 214 + 215 + 216 + 217 + 218 + 219 + 220 + 221 + 222 + 223 + 224 + 225 + 226 + 227 + 228 + 229 + 230 + 231 + 232 + 233 + 234 + 235 + 236 + 237 + 238 + 239 + 240 + 241 + 242 + 243 + 244 + 245 + 246 + 247 + 248 + 249 + 250 + 251 + 252 + 253 + 254 + 255 + 256 + 257 + 258 + 259 + 260 + 261 + 262 + 263 + 264 + 265 + 266 + 267 + 268 + 269 + 270 + 271 + 272 + 273 + 274 + 275 + 276 + 277 + 278 + 279 + 280 + 281 + 282 + 283 + 284 + 285 + 286 + 287 + 288 + 289 + 290 + 291 + 292 + 293 + 294 + 295 + 296 + 297 + 298 + 299;
}

static long chain(long x) {
    return x + 1;
}

static long chain_nest(void) {
    return chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(chain(0))))))))))))))))))));
}

static int address_taken(const unsigned char *p, unsigned long n) {
    unsigned long i;
    int s = 0;
    for (i = 0; i < n; i++) s += p[i];
    return s;
}

static int big_locals(void) {
    unsigned char small[4096];
    unsigned char big[70000];
    unsigned char huge[200000];
    unsigned long i;
    for (i = 0; i < sizeof small; i++) small[i] = (unsigned char)(i * 7);
    for (i = 0; i < sizeof big; i++) big[i] = (unsigned char)(i * 3);
    for (i = 0; i < sizeof huge; i++) huge[i] = (unsigned char)(i + 1);
    return (int)(sum_bytes(small, sizeof small) % 1000 + sum_bytes(big, sizeof big) % 1000
                 + huge[199999] + big[69999]);
}

static long far_offsets(void) {
    char a[100];
    long pad1[1000];
    char b[100];
    long pad2[9000];
    int i;
    for (i = 0; i < 1000; i++) pad1[i] = i;
    for (i = 0; i < 9000; i++) pad2[i] = i * 2;
    a[99] = 5;
    b[99] = 6;
    return pad1[999] + pad2[8998] + a[99] + b[99] + pad2[8999];
}

static int big_array_arg(void) {
    unsigned char buf[5000];
    unsigned long i;
    for (i = 0; i < sizeof buf; i++) buf[i] = 1;
    buf[4999] = 2;
    return address_taken(buf, sizeof buf);
}


struct Huge { long v[1000]; char tag; };
struct Rec { char name[100]; int vals[50]; };
struct Far { char pad[70000]; int tail; };

static struct Huge make_huge(long base) {
    struct Huge h;
    int i;
    for (i = 0; i < 1000; i++) h.v[i] = base + i;
    h.tag = 'H';
    return h;
}

static long huge_copy_checksum(void) {
    struct Huge a = make_huge(5);
    struct Huge b;
    b = a;
    b.v[0] = 100;
    return a.v[999] + b.v[0] + b.tag;
}

static long rec_array(void) {
    struct Rec recs[30];
    int i;
    long total = 0;
    for (i = 0; i < 30; i++) recs[i].vals[49] = i * 2;
    for (i = 0; i < 30; i++) total += recs[i].vals[49];
    return total;
}

static long big_int_array(void) {
    static int a[30000];
    int b[30000];
    long s = 0;
    int i;
    for (i = 0; i < 30000; i++) {
        a[i] = i;
        b[i] = i;
    }
    for (i = 0; i < 30000; i++) s += a[i] - b[i] + i;
    return s;
}

static int far_member(void) {
    struct Far f;
    f.tail = 9;
    f.pad[0] = 1;
    return f.tail + f.pad[0] + (int)(sizeof f.pad);
}

static int far_pointer(void) {
    char buf[100000];
    char *p = buf + 65537;
    memset(buf, 0, sizeof buf);
    *p = 3;
    return buf[65537] + (int)(p - buf) / 65537;
}

static long rec_frame(int n) {
    char pad[4100];
    pad[0] = (char)n;
    if (n == 0) return pad[0];
    return rec_frame(n - 1) + 1;
}

static long shadow_blocks(void) {
    long total = 0;
    int k;
    for (k = 0; k < 3; k++) {
        long big[1000];
        big[999] = k;
        {
            long big2[2000];
            big2[1999] = big[999] * 10;
            total += big2[1999];
        }
    }
    return total;
}

static long wide_products(void) {
    long a0 = 1, a1 = 2, a2 = 3, a3 = 4, a4 = 5, a5 = 6, a6 = 7, a7 = 8;
    long a8 = 9, a9 = 10, a10 = 11, a11 = 12, a12 = 13, a13 = 14, a14 = 15, a15 = 16;
    return a0 * a1 + a2 * a3 + a4 * a5 + a6 * a7 + a8 * a9 + a10 * a11 + a12 * a13 + a14 * a15
         + (a0 - a1) * (a2 - a3) * (a4 - a5) * (a6 - a7) + (a8 - a9) * (a10 - a11) * (a12 - a13)
         * (a14 - a15);
}

int main(void) {
    ASSERT(59106, sum_frame_200());
    ASSERT(361, deep_nest());
    ASSERT(44850, wide_sum());
    ASSERT(20, chain_nest());
    ASSERT(1093, big_locals());
    ASSERT(37004, far_offsets());
    ASSERT(5001, big_array_arg());
    ASSERT(1004, make_huge(5).v[999]);
    ASSERT(1176, huge_copy_checksum());
    ASSERT(870, rec_array());
    ASSERT(449985000L, big_int_array());
    ASSERT(70010, far_member());
    ASSERT(4, far_pointer());
    ASSERT(50, rec_frame(50));
    ASSERT(30, shadow_blocks());
    ASSERT(746, wide_products());
    ASSERT(70000, __builtin_offsetof(struct Far, tail));
    printf("OK\n");
    return 0;
}
