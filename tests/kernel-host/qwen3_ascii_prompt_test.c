#include <qwen3_ascii_prompt.h>
#include <stdio.h>
#include <string.h>

static int64_t file_read(void *ctx, uint64_t off, uint8_t *out, uint64_t n)
{
    FILE *f = ctx;
    return fseek(f, (long)off, SEEK_SET) ? -1 : (int64_t)fread(out, 1, (size_t)n, f);
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed at line %d\n", __LINE__); return 1; } } while (0)

struct reference { const char *prompt; int n; uint32_t ids[12]; };

/* Hugging Face tokenizers 0.21.4, published Qwen3-0.6B tokenizer.json
 * SHA256 aeb13307a71acd8fe81861d94ad54ab689df773318809eed3cbe794b4492dae4,
 * encode(prompt, add_special_tokens=False). */
static const struct reference official[] = {
    {"Open Notes",2,{5002,18068}}, {" Open  Notes  ",4,{5264,220,18068,256}},
    {"open 123!",6,{2508,220,16,17,18,0}},
    {"DON'T stop, I'll go.",8,{84641,17323,2936,11,358,3278,728,13}},
    {"we'RE ok!!",4,{896,94153,5394,2928}}, {"'m...'d",3,{2776,73338,67}},
    {" x+y = 007",7,{856,43010,284,220,15,15,22}}, {"  ",1,{256}},
    {"open   3",4,{2508,256,220,18}}, {"open:Notes?!",4,{2508,25,21667,25984}},
    {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
     8,{69440,69440,69440,69440,69440,69440,69440,69440}}
};

int main(int argc, char **argv)
{
    uint32_t out[64] = {12345};
    FILE *f;
    if (argc == 2) {
        f = fopen(argv[1], "rb");
        CHECK(f && fseek(f, 0, SEEK_END) == 0);
        long size = ftell(f);
        for (size_t i = 0; i < sizeof(official)/sizeof(official[0]); ++i) {
            const struct reference *r = &official[i];
            CHECK(q3p_encode_ascii(file_read, f, size, (const uint8_t *)r->prompt,
                                   strlen(r->prompt), out, 64) == r->n);
            CHECK(memcmp(out, r->ids, (size_t)r->n * sizeof(*out)) == 0);
        }
        CHECK(fclose(f) == 0);
        puts("qwen3_ascii_prompt: 11 official-tokenizer comparisons passed");
        return 0;
    }
    /* Single ranked pair: O (46) + p (79) -> 256. */
    uint8_t table[] = {'A','U','R','Q','T','M','1',0,1,1,0,0,1,0,0,0,
                       46,0,0,0,79,0,0,0,0,1,0,0,0,0,0,0};
    f = tmpfile();
    CHECK(f && fwrite(table, 1, sizeof(table), f) == sizeof(table));
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"Op9 Op",6,out,4) == 4);
    CHECK(out[0] == 256 && out[1] == 24 && out[2] == 220 && out[3] == 256);
    out[0] = 12345;
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"Op9",3,out,1) == Q3M_E_BOUNDS);
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"<think>",7,out,64) == Q3M_E_FORMAT);
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"\xc3\xa9",2,out,64) == Q3M_E_FORMAT);
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"\n",1,out,64) == Q3M_E_FORMAT);
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),(const uint8_t *)"",65,out,64) == Q3M_E_BOUNDS);
    CHECK(q3p_encode_ascii(file_read,f,15,(const uint8_t *)"Op",2,out,64) == Q3M_E_TRUNC);
    CHECK(q3p_encode_ascii(file_read,f,sizeof(table),NULL,0,NULL,0) == 0);
    CHECK(out[0] == 12345 && fclose(f) == 0);
    puts("qwen3_ascii_prompt: synthetic and boundary cases passed");
    return 0;
}
