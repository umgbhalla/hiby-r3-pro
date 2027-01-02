/* test_text.c - hashes against published values, and every reader of outside text. */
#include "fake.h"
#include "svc_screen.h"

#include <time.h>

static void md5(const char *s, const char *want)
{
    svc_md5 m;
    uint8_t h[16];
    char x[33];
    for (size_t cut = 0; cut <= strlen(s); cut++) {     /* in two pieces, at every place */
        svc_md5_init(&m);
        svc_md5_add(&m, s, cut);
        svc_md5_add(&m, s + cut, strlen(s) - cut);
        svc_md5_end(&m, h);
        svc_hex(x, h, 16);
        CHECK_STR(x, want);
    }
}

static void hashes(void)
{
    uint8_t k[32];
    char x[65];
    CHECK_INT(svc_crc32(0, "123456789", 9), 0xcbf43926u);
    CHECK_INT(svc_crc32(svc_crc32(0, "1234", 4), "56789", 5), 0xcbf43926u);
    md5("", "d41d8cd98f00b204e9800998ecf8427e");        /* RFC 1321, A.5 */
    md5("message digest", "f96b697d7cb7938d525a2f31aaf161d0");
    md5("12345678901234567890123456789012345678901234567890123456789012345678901234567890", "57edf4a22be3c955ac49da2e2107b67a");
    /* IEEE 802.11i, H.4.3 */
    svc_wpa_psk("password", "IEEE", 4, k);
    svc_hex(x, k, 32);
    CHECK_STR(x, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    svc_wpa_psk("ThisIsAPassword", "ThisIsASSID", 11, k);
    svc_hex(x, k, 32);
    CHECK_STR(x, "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af");
    clock_t t = clock();
    for (int i = 0; i < 20; i++) svc_wpa_psk("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "ZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZ", 32, k);
    svc_hex(x, k, 32);
    CHECK_STR(x, "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62");
    printf("  host, with sanitizers: Wi-Fi key %.1f ms\n", (double)(clock() - t) * 1000 / CLOCKS_PER_SEC / 20);
}

static void texts(void)
{
    char b[64], m[18];
    CHECK_INT(svc_is_mac("AA:bb:00:11:22:33"), 1);
    CHECK_INT(svc_is_mac("AA:bb:00:11:22:33 "), 0);
    CHECK_INT(svc_is_mac("AA_bb_00_11_22_33"), 0);
    CHECK_INT(svc_is_mac("AA:bb:00:11:22:3g"), 0);
    CHECK_INT(svc_is_mac(""), 0);
    CHECK_INT(svc_find_mac("x dev_aa_BB_00_11_22_33/y", m), 1);
    CHECK_STR(m, "AA:BB:00:11:22:33");
    CHECK_INT(svc_find_mac("aa:bb:cc", m), 0);
    svc_copy(b, 5, "ab\xc3\xa9\xc3\xa9");
    CHECK_STR(b, "ab\xc3\xa9");
    svc_copy(b, 4, "ab\xc3\xa9");
    CHECK_STR(b, "ab");
    svc_clean(b, sizeof b, "a\n\x1b[2J\xff\xc0\xaf z\xed\xa0\x80");
    CHECK_STR(b, "a  [2J??? z???");
    CHECK_INT(svc_num("  42\n", -1), 42);
    CHECK_INT(svc_num("999999999999999999999999", -1), -1);
    CHECK_INT(svc_num("abc", 7), 7);
    CHECK_INT(svc_ssid_decode("a\\x00b", 6, b), -1);
    CHECK_INT(svc_ssid_decode("a\\\\\\\"\\n\\xff", 11, b), 5);
    CHECK_STR(b, "a\\\"\n\xff");
    CHECK_INT(svc_ssid_decode("123456789012345678901234567890123", 33, b), -1);
    CHECK_INT(svc_ssid_decode("a\\x4", 4, b), -1);
    CHECK_INT(svc_line_value("bssid=x\nssid=y=z\nq", "ssid", b, sizeof b), 1);
    CHECK_STR(b, "y=z");
}

static void lists(void)
{
    svc_bt_device d[4];
    /* shapes the stock tool may use: the exact one is a device check */
    const char *a = "{\"AA:BB:CC:00:00:01\":{\"Name\":\"One\",\"UUIDs\":[\"0000110b-0000-1000-8000-00805f9b34fb\"],\"Connected\":1},"
                    "\"AA:BB:CC:00:00:02\":{\"Alias\":\"Two\",\"Name\":\"no\",\"Icon\":\"phone\",\"Paired\":\"yes\"}}";
    CHECK_INT(svc_bt_list_parse(a, strlen(a), d, 4), 2);
    CHECK_STR(d[0].name, "One");
    CHECK_INT(d[0].audio, 1);
    CHECK_INT(d[0].connected, 1);
    CHECK_STR(d[1].name, "Two");
    CHECK_INT(d[1].audio, 0);
    CHECK_INT(d[1].paired, 1);
    a = "Head (x) phones (AA:BB:CC:00:00:03)\r\n\nrubbish\nAA:BB:CC:00:00:04\n";
    CHECK_INT(svc_bt_list_parse(a, strlen(a), d, 4), 2);
    CHECK_STR(d[0].name, "Head  x  phones");
    CHECK_STR(d[1].name, "AA:BB:CC:00:00:04");
    a = "Link to 11:22:33:44:55:66 (AA:BB:CC:00:00:06)\n";       /* a name that holds an address: the last one is it */
    CHECK_INT(svc_bt_list_parse(a, strlen(a), d, 4), 1);
    CHECK_STR(d[0].addr, "AA:BB:CC:00:00:06");
    CHECK_INT(svc_bt_list_parse("", 0, d, 4), 0);
    a = "[{\"Address\":\"AA:BB:CC:00:00:05\",\"Name\":\"\\ud83d\\ude00\\u0000\\n\\ud800\"}]";
    CHECK_INT(svc_bt_list_parse(a, strlen(a), d, 4), 1);
    CHECK_STR(d[0].name, "\xf0\x9f\x98\x80? ?");

    /* every cut, every flipped bit, and random soup. The sanitizers are the judge. */
    /* measured: /data/bt_scan.txt of firmware 2.2, name and address changed */
    a = "{\n\t\"DEVICE\":\t[{\n\t\t\t\"MAC\":\t\"AA:BB:CC:00:00:07\",\n\t\t\t\"Name\":\t\"Desk\",\n\t\t\t\"Alias\":\t\"Desk\",\n"
        "\t\t\t\"Icon\":\t\"computer\",\n\t\t\t\"Class\":\t3670284,\n\t\t\t\"LegacyPairing\":\tfalse,\n\t\t\t\"Paired\":\tfalse,\n"
        "\t\t\t\"RSSI\":\t-59,\n\t\t\t\"UUIDs\":\t[\"AudioSource\"]\n\t\t}]\n}\n";
    CHECK_INT(svc_bt_list_parse(a, strlen(a), d, 4), 1);
    CHECK_STR(d[0].addr, "AA:BB:CC:00:00:07");
    CHECK_STR(d[0].name, "Desk");
    CHECK_INT(d[0].paired, 0);
    CHECK_INT(d[0].audio, 0);
    a = "{\"devices\":[{\"Name\":\"A\\u00e9\\\"\",\"Address\":\"AA:BB:CC:00:00:01\",\"Class\":2360324,\"UUIDs\":[[\"x\",{}],\"AudioSink\"]},"
        "{\"Address\":\"AA:BB:CC:00:00:02\",\"Connected\":true}]}";
    size_t n = strlen(a);
    for (size_t i = 0; i < n * 9; i++) {
        size_t len = i < n ? i : n;
        char *c = malloc(len ? len : 1);               /* exact size: one byte too far is seen */
        memcpy(c, a, len);
        if (i >= n) c[(i - n) / 8] ^= (char)(1 << ((i - n) % 8));
        int r = svc_bt_list_parse(c, len, d, 1);
        CHECK(r >= 0 && r <= 1);
        for (int k = 0; k < r; k++) CHECK(svc_is_mac(d[k].addr) && memchr(d[k].name, 0, sizeof d[k].name));
        free(c);
    }
    srand(3);
    static const char soup[] = "{}[]\",:\\u0AaF_ \n1tAddress";
    for (int i = 0; i < 200000; i++) {
        char c[96];
        size_t len = (size_t)rand() % sizeof c;
        for (size_t k = 0; k < len; k++) c[k] = soup[(size_t)rand() % (sizeof soup - 1)];
        char *e = malloc(len ? len : 1);
        memcpy(e, c, len);
        svc_bt_list_parse(e, len, d, 4);
        char out[33];
        svc_ssid_decode(e, len, out);
        free(e);
    }
    checks += 200000;
}

static void screen(void)
{
    svc_screen s;
    CHECK_INT(svc_screen_level(0), 14);
    CHECK_INT(svc_screen_level(50), 134);
    CHECK_INT(svc_screen_level(100), 255);
    CHECK_INT(svc_screen_level(1000), 255);
    svc_screen_init(&s, 50, 10000, 20000, 1000);
    CHECK_INT(svc_screen_step(&s, 1000, 0), 134);
    CHECK_INT(svc_screen_next(&s), 11000);
    CHECK_INT(svc_screen_step(&s, 11000, 0), svc_screen_level(10));
    CHECK_INT(svc_screen_next(&s), 21000);
    CHECK_INT(svc_screen_touch(&s, 12000), 0);
    CHECK_INT(svc_screen_step(&s, 21000, 0), 134);
    CHECK_INT(svc_screen_step(&s, 32000, 0), 0);
    CHECK_INT(svc_screen_next(&s), -1);
    CHECK_INT(svc_screen_step(&s, 99000, 1), 0);        /* holding does not switch it on */
    CHECK_INT(svc_screen_touch(&s, 100000), 1);
    CHECK_INT(svc_screen_step(&s, 500000, 1), 134);
    CHECK_INT(svc_screen_step(&s, 505000, 0), 134);
    svc_screen_off(&s);
    CHECK_INT(svc_screen_step(&s, 505000, 0), 0);
    svc_screen_init(&s, 5, 0, 0, 0);
    CHECK_INT(svc_screen_step(&s, INT64_MAX / 2, 0), svc_screen_level(5));
    CHECK_INT(svc_screen_next(&s), -1);
}

int main(void)
{
    hashes();
    texts();
    lists();
    screen();
    printf("test_text: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
