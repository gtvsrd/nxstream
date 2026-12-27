# Testes que rodam no PC (sem Switch e sem rede)
CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -g -fsanitize=address,undefined \
           -I../source -I../third_party/cjson
FONTES  := test_parse.c \
           ../source/auth/auth_parse.c \
           ../source/auth/auth_store.c \
           ../source/api/xapi_parse.c \
           ../source/api/xnuvem_parse.c \
           ../source/media/h264_info.c \
           ../third_party/cjson/cJSON.c

.PHONY: all run clean
all: run

test_parse: $(FONTES)
	$(CC) $(CFLAGS) -o $@ $(FONTES)

test_input: test_input.c ../source/input/pacote_input.c
	$(CC) $(CFLAGS) -o $@ test_input.c ../source/input/pacote_input.c

test_montador: test_montador.c ../source/net/montador.c ../source/net/montador.h
	$(CC) $(CFLAGS) -o $@ test_montador.c ../source/net/montador.c

test_vibracao: test_vibracao.c ../source/input/vibracao.c ../source/input/vibracao.h
	$(CC) $(CFLAGS) -o $@ test_vibracao.c ../source/input/vibracao.c -lm

test_jitter: test_jitter.c ../source/media/jitter.c ../source/media/jitter.h
	$(CC) $(CFLAGS) -o $@ test_jitter.c ../source/media/jitter.c

test_ajustes: test_ajustes.c ../source/core/ajustes.c ../source/core/ajustes.h
	$(CC) $(CFLAGS) -o $@ test_ajustes.c ../source/core/ajustes.c ../third_party/cjson/cJSON.c -lm

test_catalogo: test_catalogo.c ../source/api/xnuvem.c ../source/api/xnuvem_parse.c ../source/api/config.h
	$(CC) $(CFLAGS) -o $@ test_catalogo.c ../source/api/xnuvem_parse.c ../third_party/cjson/cJSON.c -pthread

test_toque: test_toque.c ../source/input/toque.c ../source/input/toque.h
	$(CC) $(CFLAGS) -o $@ test_toque.c ../source/input/toque.c

run: test_toque test_catalogo test_parse test_input test_montador test_vibracao test_ajustes test_jitter
	./test_toque
	./test_catalogo
	./test_parse
	./test_input
	./test_montador
	./test_vibracao
	./test_ajustes
	./test_jitter

clean:
	rm -f test_toque test_catalogo test_parse test_input test_montador test_vibracao test_ajustes test_jitter teste_token.json teste_token.json.tmp
