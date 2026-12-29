/* gen_objs GAMEDIR OUTDIR: input scripts for the scripted things of chapters 2 to 4 (GAMEDIR is only read).
 *   o<MAP>_<TARGET>.in: the player beside a scenery object, a person or a zone, one of each kind of script (= the set of commands a click on it
 *   or a step into it can reach) that no map of chapter 1 has, and NCHEST chests; he clicks it six times (a zone once), so a talk runs to its end.
 * cc -Isrc/core tools/difftest/gen_objs.c build/libsfcore.a -lm -o gen_objs */
#include "map.h"
#include "mct.h"
#include "nav.h"
#include "scs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAXK = 4000, PER_KIND = 2, NCHEST = 12 };

typedef struct { int type, net, what; char ops[SF_SCS_NOPCODES]; } kind_t;

static void reach(const sf_scs *s, int st, char *seen, char *ops) {
    if (st < 0 || st >= s->nsentences || seen[st]) return;
    seen[st] = 1;
    for (int i = 0; i < s->sentences[st].ncmds; i++) {
        const sf_scs_cmd *c = &s->sentences[st].cmds[i];
        if (c->opcode < 0 || c->opcode >= SF_SCS_NOPCODES) continue;
        ops[c->opcode] = c->opcode != SF_SCS_OP_IF;
        if (c->opcode == SF_SCS_OP_IF) /* the bodies are its last operands */
            for (int k = c->nops > 2 ? c->nops - 2 : 0; k < c->nops; k++)
                if (c->ops[k].type == 0) reach(s, c->ops[k].value, seen, ops);
        if (c->opcode == SF_SCS_OP_ROUTIN || c->opcode == SF_SCS_OP_ROUTINNET)
            for (int j = 0; j < s->nstatus; j++)
                if (s->status[j].type == SF_SCS_ST_ROUTIN && c->nops && s->status[j].param == c->ops[0].value) reach(s, s->status[j].sentence, seen, ops);
    }
}

static int chapter1(int n) {
    return n < 7 || (n >= 10000 && n < 10006) || (n >= 1000000 && n < 1060000) || (n >= 99000000 && n < 99000007);
}

/* A free spot `r` or more from (x, y), the first of eight directions. */
static int stand(const sf_nav *nav, int32_t x, int32_t y, int32_t out[2]) {
    static const int32_t box[4] = { -90, -90, 90, 90 };
    static const int d[8][2] = { { -1, -1 }, { 1, 1 }, { -1, 0 }, { 0, -1 }, { 1, 0 }, { 0, 1 }, { 1, -1 }, { -1, 1 } };
    for (int r = 280; r <= 640; r += 60)
        for (int k = 0; k < 8; k++) {
            const int32_t p[2] = { x + d[k][0] * r, y + d[k][1] * r };
            if (!sf_nav_area_free(nav, p, box, 0, NULL, 0, 0)) continue;
            out[0] = p[0];
            out[1] = p[1];
            return 1;
        }
    return 0;
}

int main(int argc, char **argv) {
    static kind_t seen1[MAXK], seen2[MAXK];
    static int count[MAXK];
    int n1 = 0, n2 = 0, chests = 0, made = 0, nowhere = 0;
    if (argc != 3) return fprintf(stderr, "gen_objs GAMEDIR OUTDIR\n"), 2;
    for (int pass = 0; pass < 2; pass++) /* chapter 1 first */
        for (int n = 0; n < 100000000; n = n == 5000000 ? 99000000 : n + 1) {
            char p[2048];
            if (chapter1(n) == pass || n >= 99000100) { if (n >= 99000100) break; continue; }
            snprintf(p, sizeof p, "%s/Scenario/%08d/Scenario.Scs", argv[1], n);
            FILE *f = fopen(p, "rb");
            if (!f) continue;
            fclose(f);
            sf_scs s;
            sf_mct m;
            sf_map map;
            sf_nav nav;
            if (sf_scs_load(&s, p) != 0) continue;
            snprintf(p, sizeof p, "%s/Scenario/%08d/Scenario.Mct", argv[1], n);
            if (sf_mct_load(&m, p) != 0) continue;
            int has_nav = 0, map_chest = 0;
            for (int j = 0; j < s.nstatus; j++) {
                const sf_scs_status *t = &s.status[j];
                if (t->type != SF_SCS_ST_CHECK && t->type != SF_SCS_ST_ONJUDGE) continue;
                int32_t x = 0, y = 0;
                kind_t k;
                memset(&k, 0, sizeof k);
                k.type = t->type;
                k.net = t->param;
                for (int i = 0; i < m.nobjs; i++)
                    if (m.objs[i].id == t->target - 10000000) { x = m.objs[i].x; y = m.objs[i].y; k.what = 1; }
                for (int i = 0; i < m.nnpcs; i++)
                    if (m.npcs[i].id == t->target - 12000000) { x = m.npcs[i].x; y = m.npcs[i].y; k.what = 2; }
                if (!k.what) continue;
                char *seen = calloc((size_t)s.nsentences + 1, 1);
                reach(&s, t->sentence, seen, k.ops);
                free(seen);
                if (!pass) {
                    if (n1 < MAXK) seen1[n1++] = k;
                    continue;
                }
                int known = 0, i2 = 0;
                for (int i = 0; i < n1 && !known; i++) known = !memcmp(&seen1[i], &k, sizeof k);
                while (i2 < n2 && memcmp(&seen2[i2], &k, sizeof k)) i2++;
                if (i2 == n2 && n2 < MAXK - 1) seen2[n2++] = k;
                const int chest = k.what == 1 && k.type == SF_SCS_ST_CHECK && k.ops[SF_SCS_OP_CREATEITEMTABLE];
                if (known ? !chest || map_chest || chests >= NCHEST || n % 3 : count[i2] >= PER_KIND) continue;
                if (!has_nav) {
                    if (sf_map_load(&map, argv[1], m.map_name) != 0 || sf_nav_build(&nav, &map) != 0) break;
                    has_nav = 1;
                    for (int i = 0; i < m.nobjs; i++) {
                        const sf_mct_obj *o = &m.objs[i];
                        if (o->solid) sf_nav_block_rect(&nav, o->x + o->rect[0], o->y + o->rect[1], o->x + o->rect[2], o->y + o->rect[3]);
                    }
                }
                int32_t at[2];
                if (!stand(&nav, x, y, at)) { nowhere++; continue; }
                if (known) { chests++; map_chest = 1; }
                count[i2]++;
                snprintf(p, sizeof p, "%s/o%08d_%d.in", argv[2], n, (int)t->target);
                if (!(f = fopen(p, "w"))) return perror(p), 1;
                fprintf(f, "# %s of %d:", k.type == SF_SCS_ST_CHECK ? "CHECK" : "ONJUDGE", (int)t->target);
                for (int o = 0; o < SF_SCS_NOPCODES; o++)
                    if (k.ops[o]) fprintf(f, " %s", sf_scs_opcode_name(o));
                const int dx = x - at[0], dy = y - at[1], up = k.what == 2 ? 25 : k.type == SF_SCS_ST_CHECK ? 12 : 0;
                fprintf(f, "\n# spawnat: %08d %d %d\n# park: 3000\n# mksave: 6 %d weapon=0 scenario=%d:0\n0 move 320 246\n1000 shot s0\n", n, (int)at[0], (int)at[1],
                        n / 1000000 == 2 ? 45 : n / 1000000 == 3 ? 70 : 95, n);
                for (int c = 0; c < 6; c++) {
                    if (!c || k.type == SF_SCS_ST_CHECK) /* a zone may lead to another map, whose LOADING screen eats clicks */
                        fprintf(f, "%d click %d %d\n", 2000 + 2500 * c, 320 + (int)lround((dx - dy) * 0.2), 246 - up + (int)lround((dx + dy) * 0.0792));
                    fprintf(f, "%d shot s%d\n", 4000 + 2500 * c, c + 1);
                }
                fprintf(f, "18000 end\n");
                fclose(f);
                made++;
            }
            if (has_nav) { sf_nav_free(&nav); }
            sf_mct_free(&m);
            sf_scs_free(&s);
        }
    printf("%d scenes, %d of them chests; %d kinds, chapter 1 had %d objects; %d with no free spot beside them\n", made, chests, n2, n1, nowhere);
    return 0;
}
