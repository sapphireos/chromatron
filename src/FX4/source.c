#include "source.h"

#include <stdlib.h>
#include <string.h>

#define FX4_SOURCE_ESCAPE       0xff

typedef struct{
    uint8_t *data;
    size_t len;
    size_t cap;
} source_buffer_t;

typedef struct{
    uint8_t id;
    const char *text;
} source_keyword_t;

/* IDs are part of the file format. Do not renumber; bump the format
 * version if the dictionary changes so old readers reject new files. */
static const source_keyword_t source_keywords[] = {
    { 1,  "number" },
    { 2,  "fixed16" },
    { 3,  "bool" },
    { 4,  "string" },
    { 5,  "object" },
    { 6,  "function" },
    { 7,  "coroutine" },
    { 8,  "return" },
    { 9,  "while" },
    { 10, "continue" },
    { 11, "publish" },
    { 12, "assert" },
    { 13, "else" },
    { 14, "delay" },
    { 15, "false" },
    { 16, "true" },
    { 17, "for" },
    { 18, "break" },
    { 19, "fn" },
    { 20, "co" },
    { 21, "if" },
    { 22, "in" },
    { 23, "or" },
    { 24, "and" },
    { 25, "rate" },
    { 26, "yield" },
};

static void buffer_free(source_buffer_t *buffer){

    free(buffer->data);
    buffer->data = NULL;
    buffer->len = 0;
    buffer->cap = 0;
}

static int buffer_init(source_buffer_t *buffer, size_t capacity){

    if(capacity == 0){

        capacity = 1;
    }

    buffer->data = malloc(capacity);

    if(buffer->data == NULL){

        buffer->len = 0;
        buffer->cap = 0;

        return -1;
    }

    buffer->len = 0;
    buffer->cap = capacity;

    return 0;
}

static int buffer_append(
    source_buffer_t *buffer,
    const uint8_t *data,
    size_t len){

    if(buffer->len > buffer->cap || len > buffer->cap - buffer->len){

        return -1;
    }

    if(len != 0){

        memcpy(buffer->data + buffer->len, data, len);
        buffer->len += len;
    }

    return 0;
}

static int buffer_append_byte(source_buffer_t *buffer, uint8_t value){

    return buffer_append(buffer, &value, 1);
}

static int buffer_append_limited(
    source_buffer_t *buffer,
    const uint8_t *data,
    size_t len,
    size_t limit){

    if(len > limit || buffer->len > limit - len){

        return -1;
    }

    return buffer_append(buffer, data, len);
}

static int buffer_take(
    source_buffer_t *buffer,
    uint8_t **output,
    size_t *output_len){

    if(buffer->data == NULL || buffer->len >= buffer->cap){

        return -1;
    }

    buffer->data[buffer->len] = 0;
    *output = buffer->data;
    *output_len = buffer->len;

    buffer->data = NULL;
    buffer->len = 0;
    buffer->cap = 0;

    return 0;
}

static int is_ident_start(uint8_t value){

    return (value >= 'a' && value <= 'z') ||
           (value >= 'A' && value <= 'Z') || value == '_';
}

static int is_ident_char(uint8_t value){

    return is_ident_start(value) ||
           (value >= '0' && value <= '9');
}

static int is_rle_whitespace(uint8_t value){

    return value == ' ' || value == '\t' ||
           value == '\r' || value == '\n';
}

static const source_keyword_t *find_keyword(
    const uint8_t *text,
    size_t len){

    size_t i;

    for(i = 0; i < sizeof(source_keywords) / sizeof(source_keywords[0]); i++){

        if(strlen(source_keywords[i].text) == len &&
           memcmp(source_keywords[i].text, text, len) == 0){

            return &source_keywords[i];
        }
    }

    return NULL;
}

static const source_keyword_t *find_keyword_by_id(uint8_t id){

    size_t i;

    for(i = 0; i < sizeof(source_keywords) / sizeof(source_keywords[0]); i++){

        if(source_keywords[i].id == id){

            return &source_keywords[i];
        }
    }

    return NULL;
}

static int keyword_literal(source_buffer_t *output, uint8_t value){

    if(value == FX4_SOURCE_ESCAPE){

        uint8_t escaped[2] = { FX4_SOURCE_ESCAPE, 0 };

        return buffer_append(output, escaped, sizeof(escaped));
    }

    return buffer_append_byte(output, value);
}

static int encode_keyword(
    const uint8_t *input,
    size_t input_len,
    source_buffer_t *output){

    typedef enum{
        SOURCE_CODE,
        SOURCE_STRING,
        SOURCE_COMMENT
    } source_state_t;

    source_state_t state = SOURCE_CODE;
    size_t i = 0;

    while(i < input_len){

        uint8_t value = input[i];

        if(state == SOURCE_COMMENT){

            if(keyword_literal(output, value) < 0){

                return -1;
            }

            i++;

            if(value == '\n'){

                state = SOURCE_CODE;
            }

            continue;
        }

        if(state == SOURCE_STRING){

            if(keyword_literal(output, value) < 0){

                return -1;
            }

            i++;

            if(value == '\\' && i < input_len){

                if(keyword_literal(output, input[i]) < 0){

                    return -1;
                }

                i++;
            }
            else if(value == '"'){

                state = SOURCE_CODE;
            }

            continue;
        }

        if(value == '#'){

            if(keyword_literal(output, value) < 0){

                return -1;
            }

            i++;
            state = SOURCE_COMMENT;
            continue;
        }

        if(value == '"'){

            if(keyword_literal(output, value) < 0){

                return -1;
            }

            i++;
            state = SOURCE_STRING;
            continue;
        }

        if(is_ident_start(value)){

            size_t start = i;
            size_t token_len;
            const source_keyword_t *keyword;

            i++;

            while(i < input_len && is_ident_char(input[i])){

                i++;
            }

            token_len = i - start;
            keyword = find_keyword(input + start, token_len);

            if(keyword != NULL && token_len > 2){

                uint8_t packet[2] = { FX4_SOURCE_ESCAPE, keyword->id };

                if(buffer_append(output, packet, sizeof(packet)) < 0){

                    return -1;
                }
            }
            else{

                size_t j;

                for(j = start; j < i; j++){

                    if(keyword_literal(output, input[j]) < 0){

                        return -1;
                    }
                }
            }

            continue;
        }

        if(keyword_literal(output, value) < 0){

            return -1;
        }

        i++;
    }

    return 0;
}

static int decode_keyword(
    const uint8_t *input,
    size_t input_len,
    size_t expected_len,
    source_buffer_t *output){

    size_t i = 0;

    while(i < input_len){

        uint8_t value = input[i++];

        if(value != FX4_SOURCE_ESCAPE){

            if(buffer_append_limited(output, &value, 1, expected_len) < 0){

                return -1;
            }

            continue;
        }

        if(i >= input_len){

            return -1;
        }

        value = input[i++];

        if(value == 0){

            uint8_t literal = FX4_SOURCE_ESCAPE;

            if(buffer_append_limited(
                    output, &literal, 1, expected_len) < 0){

                return -1;
            }
        }
        else{

            const source_keyword_t *keyword = find_keyword_by_id(value);
            size_t len;

            if(keyword == NULL){

                return -1;
            }

            len = strlen(keyword->text);

            if(buffer_append_limited(
                    output, (const uint8_t *)keyword->text,
                    len, expected_len) < 0){

                return -1;
            }
        }
    }

    return output->len == expected_len ? 0 : -1;
}

static int rle_literal(source_buffer_t *output, uint8_t value){

    if(value == FX4_SOURCE_ESCAPE){

        uint8_t escaped[2] = { FX4_SOURCE_ESCAPE, FX4_SOURCE_ESCAPE };

        return buffer_append(output, escaped, sizeof(escaped));
    }

    return buffer_append_byte(output, value);
}

static int encode_rle(
    const uint8_t *input,
    size_t input_len,
    source_buffer_t *output){

    size_t i = 0;

    while(i < input_len){

        uint8_t value = input[i];
        size_t start;
        size_t remaining;

        if(!is_rle_whitespace(value)){

            if(rle_literal(output, value) < 0){

                return -1;
            }

            i++;
            continue;
        }

        start = i;

        while(i < input_len && input[i] == value){

            i++;
        }

        remaining = i - start;

        while(remaining >= 4){

            size_t count = remaining > 255 ? 255 : remaining;
            uint8_t packet[3] = {
                FX4_SOURCE_ESCAPE, value, (uint8_t)count
            };

            if(buffer_append(output, packet, sizeof(packet)) < 0){

                return -1;
            }

            remaining -= count;
        }

        while(remaining > 0){

            if(rle_literal(output, value) < 0){

                return -1;
            }

            remaining--;
        }
    }

    return 0;
}

static int decode_rle(
    const uint8_t *input,
    size_t input_len,
    size_t expected_len,
    source_buffer_t *output){

    size_t i = 0;

    while(i < input_len){

        uint8_t value = input[i++];

        if(value != FX4_SOURCE_ESCAPE){

            if(buffer_append_limited(output, &value, 1, expected_len) < 0){

                return -1;
            }

            continue;
        }

        if(i >= input_len){

            return -1;
        }

        value = input[i++];

        if(value == FX4_SOURCE_ESCAPE){

            uint8_t literal = FX4_SOURCE_ESCAPE;

            if(buffer_append_limited(
                    output, &literal, 1, expected_len) < 0){

                return -1;
            }

            continue;
        }

        if(!is_rle_whitespace(value) || i >= input_len){

            return -1;
        }

        {
            uint8_t count = input[i++];
            size_t j;

            if(count == 0){

                return -1;
            }

            for(j = 0; j < count; j++){

                if(buffer_append_limited(
                        output, &value, 1, expected_len) < 0){

                    return -1;
                }
            }
        }
    }

    return output->len == expected_len ? 0 : -1;
}

int fx4_source_encode(
    const uint8_t *input,
    size_t input_len,
    uint8_t **output,
    size_t *output_len,
    uint8_t *codec){

    source_buffer_t keyword = {0};
    source_buffer_t rle = {0};
    source_buffer_t raw = {0};
    const source_buffer_t *best;
    uint8_t best_codec;
    size_t encoded_capacity;

    if(output == NULL || output_len == NULL || codec == NULL){

        return -1;
    }

    *output = NULL;
    *output_len = 0;
    *codec = FX4_SOURCE_CODEC_RAW;

    if((input == NULL && input_len != 0) ||
       input_len > FX4_SOURCE_MAX_SIZE ||
       input_len > ((size_t)-1 - 1) / 2){

        return -1;
    }

    encoded_capacity = input_len * 2 + 1;

    if(buffer_init(&keyword, encoded_capacity) < 0 ||
       buffer_init(&rle, encoded_capacity) < 0 ||
       buffer_init(&raw, input_len + 1) < 0){

        goto error;
    }

    if(encode_keyword(input, input_len, &keyword) < 0 ||
       encode_rle(input, input_len, &rle) < 0){

        goto error;
    }

    if(rle.len < keyword.len){

        best = &rle;
        best_codec = FX4_SOURCE_CODEC_WHITESPACE_RLE;
    }
    else{

        best = &keyword;
        best_codec = FX4_SOURCE_CODEC_KEYWORD;
    }

    if(best->len < input_len){

        *output = best->data;
        *output_len = best->len;
        *codec = best_codec;

        if(best == &keyword){

            keyword.data = NULL;
        }
        else{

            rle.data = NULL;
        }
    }
    else{

        if(buffer_append(&raw, input, input_len) < 0 ||
           buffer_take(&raw, output, output_len) < 0){

            goto error;
        }
    }

    buffer_free(&keyword);
    buffer_free(&rle);
    buffer_free(&raw);

    return 0;

error:
    buffer_free(&keyword);
    buffer_free(&rle);
    buffer_free(&raw);
    *output = NULL;
    *output_len = 0;

    return -1;
}

int fx4_source_decode(
    uint8_t codec,
    const uint8_t *input,
    size_t input_len,
    size_t expected_len,
    uint8_t **output,
    size_t *output_len){

    source_buffer_t decoded = {0};
    int status = -1;

    if(output == NULL || output_len == NULL){

        return -1;
    }

    *output = NULL;
    *output_len = 0;

    if((input == NULL && input_len != 0) ||
       input_len > FX4_SOURCE_MAX_SIZE ||
       expected_len > FX4_SOURCE_MAX_SIZE){

        return -1;
    }

    if(buffer_init(&decoded, expected_len + 1) < 0){

        return -1;
    }

    if(codec == FX4_SOURCE_CODEC_RAW){

        if(input_len == expected_len &&
           buffer_append(&decoded, input, input_len) == 0){

            status = 0;
        }
    }
    else if(codec == FX4_SOURCE_CODEC_KEYWORD){

        status = decode_keyword(input, input_len, expected_len, &decoded);
    }
    else if(codec == FX4_SOURCE_CODEC_WHITESPACE_RLE){

        status = decode_rle(input, input_len, expected_len, &decoded);
    }

    if(status < 0 || decoded.len != expected_len ||
       buffer_take(&decoded, output, output_len) < 0){

        buffer_free(&decoded);
        *output = NULL;
        *output_len = 0;
        return -1;
    }

    return 0;
}

static void store16(uint8_t *output, uint16_t value){

    output[0] = (uint8_t)(value & 0xff);
    output[1] = (uint8_t)(value >> 8);
}

static void store32(uint8_t *output, uint32_t value){

    output[0] = (uint8_t)(value & 0xff);
    output[1] = (uint8_t)((value >> 8) & 0xff);
    output[2] = (uint8_t)((value >> 16) & 0xff);
    output[3] = (uint8_t)(value >> 24);
}

static uint16_t load16(const uint8_t *input){

    return (uint16_t)input[0] | ((uint16_t)input[1] << 8);
}

static uint32_t load32(const uint8_t *input){

    return (uint32_t)input[0] |
           ((uint32_t)input[1] << 8) |
           ((uint32_t)input[2] << 16) |
           ((uint32_t)input[3] << 24);
}

static int write_bytes(FILE *fp, const void *data, size_t len){

    if(len == 0){

        return 0;
    }

    return fwrite(data, 1, len, fp) == len ? 0 : -1;
}

int fx4_source_write_trailer(
    FILE *fp,
    const char *name,
    const char *path,
    const uint8_t *source,
    size_t source_len){

    size_t name_len;
    size_t path_len;
    long offset;
    uint8_t *encoded = NULL;
    size_t encoded_len = 0;
    uint8_t codec = FX4_SOURCE_CODEC_RAW;
    uint8_t footer[FX4_SOURCE_FOOTER_SIZE] = {0};
    int status = 0;

    if(fp == NULL || name == NULL || path == NULL ||
       (source == NULL && source_len != 0)){

        return -1;
    }

    name_len = strlen(name);
    path_len = strlen(path);

    if(name_len > UINT16_MAX || path_len > UINT16_MAX ||
       source_len > FX4_SOURCE_MAX_SIZE || source_len > UINT32_MAX){

        return -1;
    }

    offset = ftell(fp);

    if(offset < 0 || (uint64_t)offset > UINT32_MAX){

        return -1;
    }

    if(fx4_source_encode(
            source, source_len, &encoded, &encoded_len, &codec) < 0){

        return -1;
    }

    if(encoded_len > UINT32_MAX){

        free(encoded);
        return -1;
    }

    memcpy(footer, "FX4S", 4);
    store16(footer + 4, FX4_SOURCE_FORMAT_VERSION);
    store32(footer + 6, (uint32_t)offset);
    store32(footer + 10, (uint32_t)source_len);
    store32(footer + 14, (uint32_t)encoded_len);
    store16(footer + 18, (uint16_t)name_len);
    store16(footer + 20, (uint16_t)path_len);
    footer[22] = codec;
    footer[23] = 0;

    if(write_bytes(fp, name, name_len) < 0 ||
       write_bytes(fp, path, path_len) < 0 ||
       write_bytes(fp, encoded, encoded_len) < 0 ||
       write_bytes(fp, footer, sizeof(footer)) < 0){

        status = -1;
    }

    free(encoded);

    return status;
}

int fx4_source_extract(
    const char *fname,
    uint8_t **source,
    size_t *source_len,
    char **name,
    char **path){

    FILE *fp = NULL;
    uint8_t footer[FX4_SOURCE_FOOTER_SIZE];
    uint8_t *encoded = NULL;
    uint8_t *decoded = NULL;
    char *decoded_name = NULL;
    char *decoded_path = NULL;
    size_t decoded_len = 0;
    long file_size;
    uint64_t footer_offset;
    uint64_t source_offset;
    uint64_t payload_end;
    uint32_t source_size;
    uint32_t stored_size;
    uint16_t name_len;
    uint16_t path_len;
    uint8_t codec;

    if(source == NULL || source_len == NULL || name == NULL || path == NULL){

        return -1;
    }

    *source = NULL;
    *source_len = 0;
    *name = NULL;
    *path = NULL;

    if(fname == NULL){

        return -1;
    }

    fp = fopen(fname, "rb");

    if(fp == NULL){

        return -1;
    }

    if(fseek(fp, 0, SEEK_END) != 0){

        goto error;
    }

    file_size = ftell(fp);

    if(file_size < (long)FX4_SOURCE_FOOTER_SIZE){

        goto error;
    }

    footer_offset = (uint64_t)file_size - FX4_SOURCE_FOOTER_SIZE;

    if(fseek(fp, (long)footer_offset, SEEK_SET) != 0 ||
       fread(footer, 1, sizeof(footer), fp) != sizeof(footer)){

        goto error;
    }

    if(memcmp(footer, "FX4S", 4) != 0 ||
       load16(footer + 4) != FX4_SOURCE_FORMAT_VERSION ||
       footer[23] != 0){

        goto error;
    }

    source_offset = load32(footer + 6);
    source_size = load32(footer + 10);
    stored_size = load32(footer + 14);
    name_len = load16(footer + 18);
    path_len = load16(footer + 20);
    codec = footer[22];

    if((codec != FX4_SOURCE_CODEC_RAW &&
        codec != FX4_SOURCE_CODEC_KEYWORD &&
        codec != FX4_SOURCE_CODEC_WHITESPACE_RLE) ||
       source_size > FX4_SOURCE_MAX_SIZE ||
       stored_size > FX4_SOURCE_MAX_SIZE ||
       source_offset > footer_offset ||
       (uint64_t)name_len + path_len > footer_offset - source_offset){

        goto error;
    }

    payload_end = source_offset + name_len + path_len + stored_size;

    if(payload_end != footer_offset ||
       fseek(fp, (long)source_offset, SEEK_SET) != 0){

        goto error;
    }

    decoded_name = malloc((size_t)name_len + 1);
    decoded_path = malloc((size_t)path_len + 1);
    encoded = malloc((size_t)stored_size + 1);

    if(decoded_name == NULL || decoded_path == NULL || encoded == NULL){

        goto error;
    }

    if(fread(decoded_name, 1, name_len, fp) != name_len ||
       fread(decoded_path, 1, path_len, fp) != path_len ||
       fread(encoded, 1, stored_size, fp) != stored_size){

        goto error;
    }

    decoded_name[name_len] = 0;
    decoded_path[path_len] = 0;
    encoded[stored_size] = 0;

    if(memchr(decoded_name, '\0', name_len) != NULL ||
       memchr(decoded_path, '\0', path_len) != NULL){

        goto error;
    }

    if(fx4_source_decode(
            codec, encoded, stored_size, source_size,
            &decoded, &decoded_len) < 0 ||
       decoded_len != source_size){

        goto error;
    }

    *source = decoded;
    *source_len = decoded_len;
    *name = decoded_name;
    *path = decoded_path;

    decoded = NULL;
    decoded_name = NULL;
    decoded_path = NULL;
    free(encoded);
    fclose(fp);

    return 0;

error:
    free(encoded);
    free(decoded);
    free(decoded_name);
    free(decoded_path);

    if(fp != NULL){

        fclose(fp);
    }

    return -1;
}
