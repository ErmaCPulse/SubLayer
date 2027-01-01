# SubLayer PS5 — Makefile
#
#   make host   compila o binário de host + testes e corre os testes
#   make test   compila e corre só os testes unitários
#   make run    corre o binário de host (servidor web em :8081)
#   make ps5    tenta a build PS5 (exige ps5-payload-sdk; falha em voz
#               alta se o SDK não existir — nunca finge sucesso)
#   make clean  limpa build/
#
# A build de host testa TODA a lógica que não depende da consola
# (parser SRT, sincronização, config, servidor web). A build PS5
# está documentada no README.md e ainda não produz um .elf final.

CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -O2 -g
CPPFLAGS ?= -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L

SRC_CORE = src/log.c src/config.c src/srt.c src/subs_formats.c src/screen_card.c third_party/qrcodegen/qrcodegen.c src/sync.c src/firmware.c \
           src/position_reader.c src/overlay.c src/ps5_proc.c src/subs_import.c \
           src/datadirs.c src/home_icon.c src/home_bg.c \
           src/shellui_ipc.c src/shellui_scene.c src/shellui_detour.c \
           src/shellui_symbols.c src/shellui_inject.c src/profiles.c src/update.c
MBED = build/mbedtls
MBED_INC = -I$(MBED)/mbedtls-3.6.8/include
MBED_LIBS = $(MBED)/ps5/library/libmbedtls.a $(MBED)/ps5/library/libmbedx509.a \
            $(MBED)/ps5/library/libmbedcrypto.a
SRC_HOST = $(SRC_CORE) src/webserver.c src/main.c
SRC_SHELLUI_MODULE = src/shellui_module.c src/shellui_ipc.c src/shellui_scene.c \
                     src/shellui_detour.c src/shellui_symbols.c src/log.c
OBJ_HOST = $(SRC_HOST:src/%.c=build/host/%.o)
TEST_SRC = tests/test_all.c $(SRC_CORE) src/webserver.c

BUILD_DIR = build/host

.PHONY: all host test run ps5 clean

all: host

src/web_assets.h: src/web/index.html src/web/logo.png assets/icon0.png assets/logo_bc7.bin assets/logo_bc7.txt tools/embed.py
	python3 tools/embed.py

host: $(BUILD_DIR)/sublayer $(BUILD_DIR)/test_all
	@echo "== testes =="
	./$(BUILD_DIR)/test_all

$(BUILD_DIR)/sublayer: $(OBJ_HOST)
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -DSUBLAYER_HOST -o $@ $(OBJ_HOST) -lm

$(BUILD_DIR)/test_all: $(TEST_SRC) src/*.h src/web_assets.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -DSUBLAYER_HOST -o $@ $(TEST_SRC) -lm

build/host/%.o: src/%.c src/*.h src/web_assets.h
	@mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -DSUBLAYER_HOST -c $< -o $@

test: $(BUILD_DIR)/test_all
	./$(BUILD_DIR)/test_all

run: $(BUILD_DIR)/sublayer
	SUBLAYER_SUBS_DIR=testdata/subs ./$(BUILD_DIR)/sublayer

clean:
	rm -rf build

# ---- build PS5 (produz build/ps5/SubLayer.elf) ----
# Exige o ps5-payload-sdk (binário oficial, ps5-payload-dev/sdk).
# Procura-o em $PS5_PAYLOAD_SDK, ~/ps5-payload-sdk e /opt/ps5-payload-sdk.
# Se não existir, falha com instruções claras — nunca finge sucesso.
# O .elf produzido é o payload completo (config + SRT + sync + web
# SceNet + overlay sempre-ativo + leitor de posição), mas com uma
# limitação honesta, registada no ESTADO.md:
#   - o overlay real é o módulo injetado no SceShellUI (implementado
#     27 dez 2026, por testar na consola; ov_show na PS5 devolve -1
#     enquanto o módulo não sinalizar ready, sem fingir desenho).
# A posição em produção e a deteção de firmware já estão
# implementadas (por testar na consola); a importação de .srt da pen
# também. Por isso o .elf NÃO deve ser dado como "pronto a usar" até
# o renderer estar testado na consola.
src/cacert_data.h: third_party/cacert/cacert.pem tools/embed_ca.py
	python3 tools/embed_ca.py

$(MBED)/ps5/library/libmbedtls.a: tools/build_mbedtls.sh
	./tools/build_mbedtls.sh ps5

ps5: src/web_assets.h src/cacert_data.h $(MBED)/ps5/library/libmbedtls.a
	@SDK=""; \
	for d in "$$PS5_PAYLOAD_SDK" "$$HOME/ps5-payload-sdk" /opt/ps5-payload-sdk; do \
	  if [ -n "$$d" ] && [ -d "$$d" ]; then SDK="$$d"; break; fi; \
	done; \
	if [ -z "$$SDK" ]; then \
	  echo "ERRO: ps5-payload-sdk não encontrado."; \
	  echo "  Instala o binário oficial:"; \
	  echo "    wget https://github.com/ps5-payload-dev/sdk/releases/latest/download/ps5-payload-sdk.zip"; \
	  echo "    unzip -d /opt ps5-payload-sdk.zip   # fica em /opt/ps5-payload-sdk"; \
	  echo "  Ou define PS5_PAYLOAD_SDK com o caminho do SDK."; \
	  echo "  Sem o SDK não há build PS5 — e este alvo não finge que houve."; \
	  exit 1; \
	fi; \
	echo "SDK em $$SDK"; \
	mkdir -p build/ps5; \
	BID=$$(date +%s); \
	echo "== build id desta compilacao: $$BID =="; \
	echo "== modulo SceShellUI (sublayer_shellui.elf) =="; \
	"$$SDK/bin/prospero-clang" -std=c11 -Wall -O2 -DSUBLAYER_PS5 -DSUBLAYER_SHELLUI_MODULE -DSUBLAYER_BUILD_ID=$${BID}ULL \
	  -Wl,-e,shellui_module_main \
	  -Wl,--unresolved-symbols=ignore-all \
	  -o build/ps5/sublayer_shellui.elf \
	  src/shellui_module.c src/shellui_ipc.c src/shellui_scene.c \
	  src/shellui_detour.c src/shellui_symbols.c src/log.c; \
	echo "== embutir o modulo no payload principal =="; \
	python3 -c "import sys; d=open('build/ps5/sublayer_shellui.elf','rb').read(); out=['/* Gerado pelo Makefile a partir de build/ps5/sublayer_shellui.elf — nao editar. */','unsigned char shellui_module_embedded[] = {'] + [','.join(str(b) for b in d[i:i+16])+',' for i in range(0,len(d),16)] + ['};','unsigned int shellui_module_embedded_len = %d;' % len(d)]; open('build/ps5/shellui_module_embedded.h','w').write('\n'.join(out)+'\n')"; \
	cp build/ps5/shellui_module_embedded.h src/shellui_module_embedded.h; \
	"$$SDK/bin/prospero-clang" -std=c11 -Wall -O2 -DSUBLAYER_PS5 -DSUBLAYER_BUILD_ID=$${BID}ULL \
	  -Isrc -o build/ps5/SubLayer.elf -lSceSystemService -lSceAppInstUtil \
	  src/log.c src/config.c src/srt.c src/subs_formats.c src/screen_card.c third_party/qrcodegen/qrcodegen.c src/sync.c src/firmware.c \
	  src/position_reader.c src/overlay.c src/ps5_proc.c src/subs_import.c \
	  src/datadirs.c src/home_icon.c src/home_bg.c src/profiles.c src/update.c src/https.c \
	  src/shellui_ipc.c src/shellui_scene.c src/shellui_detour.c \
	  src/shellui_symbols.c src/shellui_inject.c \
	  src/webserver.c src/main.c $(MBED_INC) $(MBED_LIBS)
	echo "== .elf produzido =="; \
	ls -lh build/ps5/SubLayer.elf build/ps5/sublayer_shellui.elf; \
	file build/ps5/SubLayer.elf; \
	file build/ps5/sublayer_shellui.elf
