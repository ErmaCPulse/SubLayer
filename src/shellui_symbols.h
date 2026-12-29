/* SubLayer / SubLayer — tabela de símbolos externos do SceShellUI
 * por firmware.
 *
 * REGRA DO PROJETO: nunca inventar símbolos. Os símbolos do Mono e
 * do PUI que o módulo precisa são resolvidos POR NOME em tempo de
 * execução (kernel_dynlib_dlsym), a partir dos nomes das funções
 * (API pública do Mono e nomes de métodos do PUI). Não há endereços
 * fixos nesta tabela: um endereço fixo de um firmware não vale para
 * outro, e um endereço inventado rebenta o SceShellUI.
 *
 * O que esta tabela regista é: (a) os NOMES dos símbolos que o
 * módulo precisa; (b) por firmware, se cada nome já foi validado
 * (isto é, se o módulo já correu com sucesso nessa firmware e o
 * símbolo resolveu) ou se está por validar. Hoje, TODOS os firmwares
 * estão por validar — incluindo a 11.00, consola do teste MP4 — porque
 * o módulo ainda nunca correu numa consola. A 11.00 é a primeira a
 * validar, no primeiro teste MP4.
 *
 * Os nomes aqui são os nomes públicos da API do Mono
 * (mono_domain_assembly_open, mono_thread_attach, mono_compile_method,
 * mono_runtime_invoke, mono_gchandle_new, mono_object_new,
 * mono_string_new, mono_property_set_value, mono_class_get_property_from_name,
 * mono_class_get_method_from_name, mono_method_get_name, etc.) e os
 * nomes dos métodos do PUI usados pelos projetos de overlay
 * (Sce.PlayStation.PUI.Application.Update,
 * Sce.PlayStation.PUI.LayerManager.FindContainerSceneByPath,
 * Sce.PlayStation.PUI.Scene.RootWidget,
 * Sce.PlayStation.PUI.UI2.Widget.AppendChild, etc.). Estes nomes são
 * identificadores de API, não código copiado.
 *
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 */
#ifndef SUBLAYER_SHELLUI_SYMBOLS_H
#define SUBLAYER_SHELLUI_SYMBOLS_H

/* Nomes dos símbolos Mono/PUI que o módulo do ShellUI resolve por
 * nome. A ordem é a ordem de resolução no arranque do módulo. */
#define SHELLUI_SYMBOLS_COUNT 16
const char *shellui_symbol_name(int idx);

/* Estado de validação de um símbolo num firmware. */
typedef enum {
    SHELLUI_SYM_UNKNOWN = 0,   /* por validar — nunca correu */
    SHELLUI_SYM_VALIDATED = 1, /* resolveu numa consola, nesse firmware */
    SHELLUI_SYM_MISSING = 2    /* tentado e não resolveu nesse firmware */
} ShelluiSymState;

/* Perfil de símbolos de um firmware. */
typedef struct {
    const char *firmware; /* ex.: "11.00" */
    ShelluiSymState state[SHELLUI_SYMBOLS_COUNT];
    const char *notes;
} ShelluiFwSymbols;

/* Nº de perfis de firmware conhecidos. */
int shellui_fw_symbols_count(void);
/* Perfil do índice i, ou NULL. */
const ShelluiFwSymbols *shellui_fw_symbols_at(int i);
/* Perfil do firmware dado (ex.: "11.00"), ou NULL se não houver. */
const ShelluiFwSymbols *shellui_fw_symbols_for(const char *firmware);
/* 1 se TODOS os símbolos do perfil estão validados, 0 se não. */
int shellui_fw_symbols_all_validated(const ShelluiFwSymbols *p);
/* Nº de símbolos validados no perfil. */
int shellui_fw_symbols_validated_count(const ShelluiFwSymbols *p);

#endif /* SUBLAYER_SHELLUI_SYMBOLS_H */
