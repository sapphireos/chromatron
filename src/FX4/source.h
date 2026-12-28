#ifndef FX4_SOURCE_H
#define FX4_SOURCE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define FX4_SOURCE_CODEC_RAW            1
#define FX4_SOURCE_CODEC_KEYWORD        2
#define FX4_SOURCE_CODEC_WHITESPACE_RLE 3
#define FX4_SOURCE_FORMAT_VERSION       1
#define FX4_SOURCE_FOOTER_SIZE          24
#define FX4_SOURCE_MAX_SIZE             (16u * 1024u * 1024u)

/* Integer fields are little-endian on disk. */
typedef struct __attribute__((packed)){
    uint8_t magic[4];
    uint16_t version;
    uint32_t source_offset;
    uint32_t source_size;
    uint32_t stored_size;
    uint16_t name_len;
    uint16_t path_len;
    uint8_t codec;
    uint8_t flags;
} fx4_source_footer_t;

int fx4_source_encode(
    const uint8_t *input,
    size_t input_len,
    uint8_t **output,
    size_t *output_len,
    uint8_t *codec);

int fx4_source_decode(
    uint8_t codec,
    const uint8_t *input,
    size_t input_len,
    size_t expected_len,
    uint8_t **output,
    size_t *output_len);

int fx4_source_write_trailer(
    FILE *fp,
    const char *name,
    const char *path,
    const uint8_t *source,
    size_t source_len);

int fx4_source_extract(
    const char *fname,
    uint8_t **source,
    size_t *source_len,
    char **name,
    char **path);

#endif
