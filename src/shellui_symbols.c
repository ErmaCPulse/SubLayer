/* Tabela de símbolos externos por firmware (ver shellui_symbols.h).
 * Todos os perfis começam com TODOS os símbolos por validar.
 * Nenhum endereço fixo, nenhum símbolo inventado.
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0. */
#include "shellui_symbols.h"

#include <string.h>

static const char *g_names[SHELLUI_SYMBOLS_COUNT] = {
    /* Mono — resolução e invocação (API pública do Mono). */
    "mono_domain_assembly_open",
    "mono_thread_attach",
    "mono_compile_method",
    "mono_runtime_invoke",
    "mono_gchandle_new",
    "mono_object_new",
    "mono_string_new",
    "mono_property_set_value",
    "mono_class_get_property_from_name",
    "mono_class_get_method_from_name",
    /* PUI — cena e widgets (nomes de métodos do SceShellUI). */
    "Sce.PlayStation.PUI.Application.Update",
    "Sce.PlayStation.PUI.LayerManager.FindContainerSceneByPath",
    "Sce.PlayStation.PUI.Scene.RootWidget",
    "Sce.PlayStation.PUI.UI2.Widget.AppendChild",
    "Sce.PlayStation.PUI.UI2.Panel.BackgroundColor",
    "Sce.PlayStation.PUI.UI2.Label.Text",
};

const char *shellui_symbol_name(int idx) {
    if (idx < 0 || idx >= SHELLUI_SYMBOLS_COUNT) return NULL;
    return g_names[idx];
}

static const ShelluiFwSymbols g_profiles[] = {
    {
        "11.00",
        { SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN },
        "Primeira a validar (consola do teste MP4). O módulo ainda "
        "nunca correu numa consola; nenhum símbolo está validado.",
    },
    {
        "14.42",
        { SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN, SHELLUI_SYM_UNKNOWN,
          SHELLUI_SYM_UNKNOWN },
        "Consola-alvo (disco Blu-ray/4K). Por validar; só depois da "
        "11.00, com o teste de disco.",
    },
};

int shellui_fw_symbols_count(void) {
    return (int)(sizeof(g_profiles) / sizeof(g_profiles[0]));
}

const ShelluiFwSymbols *shellui_fw_symbols_at(int i) {
    if (i < 0 || i >= shellui_fw_symbols_count()) return NULL;
    return &g_profiles[i];
}

const ShelluiFwSymbols *shellui_fw_symbols_for(const char *firmware) {
    if (!firmware) return NULL;
    for (int i = 0; i < shellui_fw_symbols_count(); i++) {
        if (strcmp(g_profiles[i].firmware, firmware) == 0)
            return &g_profiles[i];
    }
    return NULL;
}

int shellui_fw_symbols_validated_count(const ShelluiFwSymbols *p) {
    if (!p) return 0;
    int n = 0;
    for (int i = 0; i < SHELLUI_SYMBOLS_COUNT; i++)
        if (p->state[i] == SHELLUI_SYM_VALIDATED) n++;
    return n;
}

int shellui_fw_symbols_all_validated(const ShelluiFwSymbols *p) {
    if (!p) return 0;
    return shellui_fw_symbols_validated_count(p) == SHELLUI_SYMBOLS_COUNT;
}
