/*
 * Unit tests for the parts of lib4d_sql that do not need a 4D server.
 */
#include "fourd_int.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);        \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static void test_type_mapping(void)
{
    CHECK(typeFromString("VK_LONG") == VK_LONG, "VK_LONG mapping");
    CHECK(typeFromString("VK_LONG8") == VK_LONG8,
          "VK_LONG8 must not be parsed as VK_LONG");
    CHECK(typeFromString("VK_LONG8 trailing") == VK_LONG8,
          "type mapping accepts a token followed by space");
    CHECK(typeFromString("VK_LONGZ") == VK_UNKNOW,
          "type mapping rejects a prefixed name");
    CHECK(typeFromString("  VK_BLOB_OBJ") == VK_BLOB_OBJ,
          "leading whitespace");
    CHECK(typeFromString("VK_OBJECT") == VK_UNKNOW,
          "VK_OBJECT is an alias, not a wire name");
    CHECK(typeFromString(NULL) == VK_UNKNOW, "NULL type");
    CHECK(strcmp(stringFromType(VK_BLOB_OBJ), "VK_BLOB_OBJ") == 0,
          "object type name");
    CHECK(strcmp(stringFromType(VK_UNKNOW), "VK_UNKNOW") == 0,
          "unknown type name");
    CHECK(vk_sizeof(VK_LONG) == 4, "LONG wire size");
    CHECK(vk_sizeof(VK_LONG8) == 8, "LONG8 wire size");
    CHECK(vk_sizeof(VK_TIMESTAMP) == 8, "timestamp wire size");
    CHECK(vk_sizeof(VK_STRING) == -1, "variable-length size");
    CHECK(vk_sizeof(VK_UNKNOW) == 0, "unknown size");
}

static void test_result_type_mapping(void)
{
    CHECK(resultTypeFromString("Result-Set ") == RESULT_SET,
          "Result-Set with the protocol's trailing space");
    CHECK(resultTypeFromString("Update-Count ") == UPDATE_COUNT,
          "Update-Count with the protocol's trailing space");
    CHECK(resultTypeFromString("nonsense") == UNKNOW, "bad result type");
    CHECK(strcmp(stringFromResultType(RESULT_SET), "Result-Set") == 0,
          "result type name");
}

static void test_utf_round_trip(void)
{
    /* U+0041, U+00E9, U+65E5, U+1F600; the last one needs a surrogate pair. */
    const unsigned char utf16[] = {
        0x41, 0x00, 0xE9, 0x00, 0xE5, 0x65, 0x3D, 0xD8, 0x00, 0xDE};
    const unsigned char expected[] = {'A', 0xC3, 0xA9, 0xE6, 0x97, 0xA5,
                                      0xF0, 0x9F, 0x98, 0x80};
    char *utf8 = NULL;
    int utf8_len = 0;
    unsigned char *back = NULL;
    int units = 0;

    CHECK(fourd_utf16le_to_utf8(utf16, 5, &utf8, &utf8_len) == 0,
          "UTF-16 to UTF-8 succeeds");
    CHECK(utf8 != NULL && utf8_len == (int)sizeof(expected),
          "UTF-8 byte count");
    CHECK(utf8 != NULL &&
              memcmp(utf8, expected, sizeof(expected)) == 0,
          "UTF-8 contents");
    CHECK(fourd_utf8_to_utf16le((const unsigned char *)utf8,
                                (size_t)utf8_len, &back, &units) == 0,
          "UTF-8 to UTF-16 succeeds");
    CHECK(units == 5 && back != NULL &&
              memcmp(back, utf16, sizeof(utf16)) == 0,
          "UTF-16 round trip");

    free(utf8);
    free(back);
}

static void test_error_is_empty_after_success(void)
{
    FOURD *cnx = fourd_init();
    FOURD_RESULT result;

    CHECK(cnx != NULL, "init");
    memset(&result, 0, sizeof(result));
    result.cnx = cnx;
    CHECK(fourd_sqlstate(cnx)[0] == '0', "new connection state");
    CHECK(fourd_errno64(cnx) == 0, "new connection error code");
    fourd_free(cnx);
}

int main(void)
{
    test_type_mapping();
    test_result_type_mapping();
    test_utf_round_trip();
    test_error_is_empty_after_success();

    if (failures != 0) {
        fprintf(stderr, "%d unit test(s) failed\n", failures);
        return 1;
    }
    printf("all unit tests passed\n");
    return 0;
}
