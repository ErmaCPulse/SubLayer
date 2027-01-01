/* SubLayer / SubLayer — módulo injetado no SceShellUI.
 *
 * Este é o segundo ELF do projeto (sublayer_shellui.elf). Corre
 * DENTRO do SceShellUI, como uma thread criada pelo injetor
 * (shellui_inject.c), e desenha a legenda com os widgets do próprio
 * sistema (Mono/PUI), na cena Home primeiro (por cima de vídeo) e
 * na Game depois.
 *
 * Mecanismo (verificado no código aberto do AniketosHEN — fonte
 * principal — e do fps-monitor-panel — fonte secundária; esta
 * implementação é escrita de raiz, em C, sem copiar os ficheiros
 * deles):
 *   - resolver os símbolos do Mono POR NOME (kernel_dynlib_dlsym),
 *     sem endereços fixos; se um símbolo não resolver, sair em
 *     silêncio, sem tocar no ShellUI;
 *   - abrir a imagem Sce.PlayStation.PUI.dll e ligar-se à cena
 *     Home (primeiro) ou Game (depois) via FindContainerSceneByPath;
 *   - construir Panel semi-transparente + Label em baixo ao centro,
 *     com gchandles fixos;
 *   - intercetar Sce.PlayStation.PUI.Application.Update com o detour
 *     mínimo (shellui_detour.c) e reconciliar a legenda a cada tick
 *     a partir do ficheiro de IPC (shellui_ipc.c);
 *   - depois do arranque, SÓ a legenda: sem nome da app, sem
 *     posição, sem indicador (o splash de 10 s com QR é outra peça,
 *     ainda por implementar — ver ESPECIFICACAO-v1.md §3.5);
 *   - escrever o marcador ready (/data/SubLayer/shellui_ready)
 *     quando os widgets estão ligados; em qualquer falha, sair sem
 *     desenhar e sem rebentar o ShellUI.
 *
 * Guarda anti-crash: o módulo nunca escreve na memória do ShellUI
 * fora do detour aceite pelo shellui_detour_prologue_len(); se o
 * prólogo de Application.Update não for reconhecido, o módulo
 * desiste (o injetor conta a falha e pára ao fim de 3).
 *
 * POR TESTAR NA CONSOLA: nunca correu numa PS5. Os nomes dos
 * símbolos, os caminhos das DLLs e o caminho da cena Home são
 * hipóteses a validar no primeiro teste MP4.
 *
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 */
#ifdef SUBLAYER_PS5

#include "shellui_detour.h"
#include "shellui_ipc.h"
#include "shellui_scene.h"
#include "shellui_symbols.h"

#include <ps5/kernel.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* --- proteção de memória SEM kernel-rw -----------------------------
 * O módulo corre dentro do SceShellUI com um entry próprio (-Wl,-e),
 * que salta o crt do SDK — por isso a kernel-rw do SDK (kernel_copyout,
 * usada por kernel_dynlib_* e kernel_mprotect) NÃO está inicializada
 * aqui e falha. A resolução de símbolos (Mono) é feita pelo INJETOR,
 * que preenche a GOT do módulo por GLOB_DAT (ver mono_resolve_all). Para
 * a proteção de memória do detour usa-se sceKernelMprotect (função
 * userland do libkernel; no jailbreak com kstuff consegue pôr RWX — o
 * "hv bypass"), que é um import do módulo resolvido pelo injetor. */
#define SUBOV_PROT_READ  0x1
#define SUBOV_PROT_WRITE 0x2
#define SUBOV_PROT_EXEC  0x4

extern int sceKernelMprotect(void *addr, size_t len, int prot);

/* --- API do Mono (tipos opacos; ponteiros resolvidos por nome) --- */
typedef struct _MonoDomain MonoDomain;
typedef struct _MonoAssembly MonoAssembly;
typedef struct _MonoImage MonoImage;
typedef struct _MonoClass MonoClass;
typedef struct _MonoObject MonoObject;
typedef struct _MonoMethod MonoMethod;
typedef struct _MonoProperty MonoProperty;
typedef struct _MonoString MonoString;
typedef uint32_t MonoGCHandle;

typedef MonoDomain *(*fn_mono_get_root_domain)(void);
typedef MonoAssembly *(*fn_mono_domain_assembly_open)(MonoDomain *,
                                                      const char *);
typedef MonoImage *(*fn_mono_assembly_get_image)(MonoAssembly *);
typedef void (*fn_mono_thread_attach)(MonoDomain *);
typedef void *(*fn_mono_compile_method)(MonoMethod *);
typedef MonoObject *(*fn_mono_runtime_invoke)(MonoMethod *, void *,
                                              void **, MonoObject **);
typedef MonoGCHandle (*fn_mono_gchandle_new)(MonoObject *, int);
typedef void *(*fn_mono_gchandle_get_target)(MonoGCHandle);
typedef MonoObject *(*fn_mono_object_new)(MonoDomain *, MonoClass *);
typedef MonoString *(*fn_mono_string_new)(MonoDomain *, const char *);
typedef MonoClass *(*fn_mono_class_from_name)(MonoImage *, const char *,
                                              const char *);
typedef MonoMethod *(*fn_mono_class_get_method_from_name)(MonoClass *,
                                                          const char *,
                                                          int);
typedef MonoProperty *(*fn_mono_class_get_property_from_name)(MonoClass *,
                                                              const char *);
typedef void (*fn_mono_property_set_value)(MonoProperty *, void *,
                                           void **, MonoObject **);

static struct {
    fn_mono_get_root_domain get_root_domain;
    fn_mono_domain_assembly_open domain_assembly_open;
    fn_mono_assembly_get_image assembly_get_image;
    fn_mono_thread_attach thread_attach;
    fn_mono_compile_method compile_method;
    fn_mono_runtime_invoke runtime_invoke;
    fn_mono_gchandle_new gchandle_new;
    fn_mono_gchandle_get_target gchandle_get_target;
    fn_mono_object_new object_new;
    fn_mono_string_new string_new;
    fn_mono_class_from_name class_from_name;
    fn_mono_class_get_method_from_name class_get_method_from_name;
    fn_mono_class_get_property_from_name class_get_property_from_name;
    fn_mono_property_set_value property_set_value;
    void *(*object_unbox)(MonoObject *);
} g_mono;

static void write_stage(const char *stage); /* fwd */

/* As funções do Mono são agora IMPORTS do módulo, resolvidos pelo
 * INJETOR por relocação GLOB_DAT contra libmonosgen-2.0.sprx (o injetor
 * tem kernel-rw e sabe fazê-lo; o próprio módulo NÃO consegue — nem
 * kernel_dynlib_* (sem kernel-rw) nem os syscalls de enumeração
 * (rebentam no contexto do ShellUI) funcionam cá dentro). Declaram-se
 * aqui como externs e o linker marca-os UND; o injetor preenche a GOT
 * antes de a thread arrancar. Se algum não resolver, o injetor aborta a
 * injeção (não corre o stager), por isso aqui já estão garantidos. */
extern MonoDomain *mono_get_root_domain(void);
extern MonoAssembly *mono_domain_assembly_open(MonoDomain *, const char *);
extern MonoImage *mono_assembly_get_image(MonoAssembly *);
extern void mono_thread_attach(MonoDomain *);
extern void *mono_compile_method(MonoMethod *);
extern MonoObject *mono_runtime_invoke(MonoMethod *, void *, void **,
                                       MonoObject **);
extern MonoGCHandle mono_gchandle_new(MonoObject *, int);
extern void *mono_gchandle_get_target(MonoGCHandle);
extern MonoObject *mono_object_new(MonoDomain *, MonoClass *);
extern MonoString *mono_string_new(MonoDomain *, const char *);
extern MonoClass *mono_class_from_name(MonoImage *, const char *, const char *);
extern MonoMethod *mono_class_get_method_from_name(MonoClass *, const char *,
                                                   int);
extern MonoProperty *mono_class_get_property_from_name(MonoClass *,
                                                       const char *);
extern void mono_property_set_value(MonoProperty *, void *, void **,
                                    MonoObject **);
extern void *mono_property_get_value(MonoProperty *, void *, void **,
                                     MonoObject **);
extern void *mono_object_unbox(MonoObject *);        /* value types */

static int mono_resolve_all(void) {
    g_mono.get_root_domain = mono_get_root_domain;
    g_mono.domain_assembly_open = mono_domain_assembly_open;
    g_mono.assembly_get_image = mono_assembly_get_image;
    g_mono.thread_attach = mono_thread_attach;
    g_mono.compile_method = mono_compile_method;
    g_mono.runtime_invoke = mono_runtime_invoke;
    g_mono.gchandle_new = mono_gchandle_new;
    g_mono.gchandle_get_target = mono_gchandle_get_target;
    g_mono.object_new = mono_object_new;
    g_mono.string_new = mono_string_new;
    g_mono.class_from_name = mono_class_from_name;
    g_mono.class_get_method_from_name = mono_class_get_method_from_name;
    g_mono.class_get_property_from_name = mono_class_get_property_from_name;
    g_mono.property_set_value = mono_property_set_value;
    g_mono.object_unbox = mono_object_unbox;
    return 1; /* imports garantidos pelo injetor (senão não corria) */
}

/* --- estado do módulo --- */
static MonoDomain *g_domain = NULL;
static MonoImage *g_pui_image = NULL;
static MonoImage *g_appsystem_image = NULL; /* Sce.Vsh.ShellUI.AppSystem.dll */
static void *g_update_trampoline = NULL;
/* Alinhado a uma página e com uma página inteira de tamanho, para que
 * ao torná-lo executável (sceKernelMprotect) não se mude a proteção de
 * outros dados do módulo que partilhassem a página. A capacidade real
 * do trampolim é SHELLUI_DETOUR_MAX_TRAMPOLINE (o resto é padding). */
static unsigned char g_trampoline[0x1000] __attribute__((aligned(0x1000)));
static int g_hook_installed = 0;
static ShelluiSceneId g_scene = SHELLUI_SCENE_NONE;
static MonoGCHandle g_panel_handle = 0;
static MonoGCHandle g_label_handle = 0;
static MonoClass *g_label_klass = NULL; /* classe do Label, guardada na construção */
static MonoClass *g_panel_klass = NULL; /* classe do Panel, para alternar Visible */
static float g_root_w = 0.0f, g_root_h = 0.0f; /* tamanho lógico da raiz */
/* Estilo já aplicado, para só refazer o trabalho Mono quando muda. */
static int g_ap_font = -1, g_ap_weight = -1;
static int g_ap_effect = -1;
/* Copias do texto a preto, por baixo do principal: 8 de contorno + 1 de
 * sombra. Usam as mesmas chamadas do Label principal (ja validadas). */
#define SUBLAYER_FX 9
static MonoGCHandle g_fx_handles[SUBLAYER_FX];
/* Cartao do QR: um contentor, escondido fora do ecra (X muito negativo). */
static MonoGCHandle g_card_handle = 0;
static float g_card_x = 0.0f;
static int g_card_on = 0, g_card_ticks = 0;
#define CARD_HIDDEN_X (-4000.0f)
/* Confirmacao de uma definicao alterada no browser: faixa propria, no
 * lado oposto ao da legenda, escondida fora do ecra. */
#define TOAST_W 720
#define TOAST_H 64
static MonoGCHandle g_toast_panel = 0, g_toast_label = 0;
static int g_toast_on = 0, g_toast_ticks = 0;
static char g_ap_color[8] = "";
static int g_ap_margin = -1, g_ap_pos = -1;
static ShelluiCue g_last_cue;
static int g_have_cue = 0;

static void write_ready(void) {
    FILE *f = fopen(SHELLUI_IPC_READY_PATH, "w");
    if (f) {
        fprintf(f, "shellui ready pid %d scene %d\n", getpid(), (int)g_scene);
        fclose(f);
    }
}

static void write_failed(const char *why) {
    char path[300];
    snprintf(path, sizeof(path), "%s_failed", SHELLUI_IPC_READY_PATH);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "shellui failed: %s\n", why);
        fclose(f);
    }
}

/* Marcador de progresso: o módulo sobrescreve-o a cada etapa, para que,
 * se a thread rebentar antes de ready/_failed, o host veja a ÚLTIMA
 * etapa alcançada (lê <ready>_stage no timeout). Escreve-se com fsync
 * implícito (fclose) a cada etapa. */
static void write_stage(const char *stage) {
    char path[300];
    snprintf(path, sizeof(path), "%s_stage", SHELLUI_IPC_READY_PATH);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%s\n", stage);
        fclose(f);
    }
}

/* Define uma propriedade Mono (string) num objeto. */
static int set_prop_string(void *obj, MonoClass *klass, const char *prop,
                           const char *value) {
    if (!obj || !klass || !prop) return -1;
    MonoProperty *p =
        g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    MonoString *s = g_mono.string_new(g_domain, value ? value : "");
    if (!s) return -1;
    void *args[1];
    args[0] = s;
    MonoObject *exc = NULL;
    g_mono.property_set_value(p, obj, args, &exc);
    return exc ? -1 : 0;
}

/* Define uma propriedade Mono (int) num objeto. */
static int set_prop_int(void *obj, MonoClass *klass, const char *prop,
                        int value) {
    if (!obj || !klass || !prop) return -1;
    MonoProperty *p =
        g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    void *args[1];
    args[0] = &value;
    MonoObject *exc = NULL;
    g_mono.property_set_value(p, obj, args, &exc);
    return exc ? -1 : 0;
}

/* Propriedade float (X/Y/Width/Height no UI2). */
static int set_prop_float(void *obj, MonoClass *klass, const char *prop,
                          float value) {
    if (!obj || !klass || !prop) return -1;
    MonoProperty *p = g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    void *args[1];
    args[0] = &value;
    MonoObject *exc = NULL;
    g_mono.property_set_value(p, obj, args, &exc);
    return exc ? -1 : 0;
}

/* Propriedade bool. */
static int set_prop_bool(void *obj, MonoClass *klass, const char *prop,
                         int value) {
    if (!obj || !klass || !prop) return -1;
    MonoProperty *p = g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    unsigned char b = value ? 1 : 0;
    void *args[1];
    args[0] = &b;
    MonoObject *exc = NULL;
    g_mono.property_set_value(p, obj, args, &exc);
    return exc ? -1 : 0;
}

/* Lê uma propriedade float (ex.: Width/Height do RootWidget) para saber o
 * espaço de coordenadas real da cena. mono_property_get_value devolve um
 * objeto empacotado (boxed float); desempacota-se. 0 ok, -1 falha. */
static int get_prop_float(void *obj, MonoClass *klass, const char *prop,
                          float *out) {
    if (!obj || !klass || !prop || !out) return -1;
    MonoProperty *p = g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    MonoObject *exc = NULL;
    MonoObject *boxed = mono_property_get_value(p, obj, NULL, &exc);
    if (exc || !boxed) return -1;
    void *data = g_mono.object_unbox(boxed);
    if (!data) return -1;
    *out = *(float *)data;
    return 0;
}

/* Propriedade cujo valor é um objeto Mono (ex.: TextColor, Font). */
static int set_prop_obj(void *obj, MonoClass *klass, const char *prop,
                        void *value) {
    if (!obj || !klass || !prop || !value) return -1;
    MonoProperty *p = g_mono.class_get_property_from_name(klass, prop);
    if (!p) return -1;
    void *args[1];
    args[0] = value;
    MonoObject *exc = NULL;
    g_mono.property_set_value(p, obj, args, &exc);
    return exc ? -1 : 0;
}

/* Corre o construtor sem argumentos de um objeto JÁ alocado (object_new).
 * NÃO usamos mono_runtime_object_init: com o endereço correto (confirmado
 * no log, em libmonosgen) ela REBENTA na consola. Em vez disso seguimos o
 * padrão provado do AniketosHEN (helper Invoke<>): obter o método ".ctor"
 * (0 args), COMPILÁ-LO primeiro (mono_compile_method — essencial no Mono
 * AOT da PS5) e invocá-lo por runtime_invoke, que já sabemos funcionar
 * nesta thread (o AppendChild usa-o). Devolve 0 se ok, -1 se falhou. */
/* Devolve 0 ok, -1 o .ctor (0 args) lançou exceção, -3 sem .ctor de 0
 * args encontrado. NÃO procura .ctor com argumentos (invocá-lo com NULL
 * args CRASHA a consola a sério — foi o que aconteceu na build 7a8bf7a3). */
static int construct_object(MonoClass *klass, void *obj) {
    if (!klass || !obj) return -3;
    MonoMethod *ctor = g_mono.class_get_method_from_name(klass, ".ctor", 0);
    if (!ctor) return -3;
    if (g_mono.compile_method) g_mono.compile_method(ctor);
    MonoObject *exc = NULL;
    g_mono.runtime_invoke(ctor, obj, NULL, &exc);
    return exc ? -1 : 0;
}

/* Cria um Sce.PlayStation.PUI.UI2.UIFont (value type) — size em pontos,
 * style (1=Bold), weight (900=black). Sem Font, o Label não desenha texto
 * (comprovado no AniketosHEN CreateUIFont + Set "Font"). */
static void *make_uifont(int size, int style, int weight) {
    MonoClass *c = g_mono.class_from_name(g_pui_image,
                                          "Sce.PlayStation.PUI.UI2", "UIFont");
    if (!c) return NULL;
    MonoObject *boxed = g_mono.object_new(g_domain, c);
    if (!boxed) return NULL;
    void *inst = g_mono.object_unbox(boxed);
    if (!inst) inst = boxed;
    MonoMethod *ctor = g_mono.class_get_method_from_name(c, ".ctor", 3);
    if (!ctor) return NULL;
    if (g_mono.compile_method) g_mono.compile_method(ctor);
    void *args[3];
    args[0] = &size; args[1] = &style; args[2] = &weight;
    MonoObject *exc = NULL;
    g_mono.runtime_invoke(ctor, inst, args, &exc);
    if (exc) return NULL;
    return inst;
}

/* Cria um Sce.PlayStation.PUI.UIColor (value type) e devolve o ponteiro
 * para a instância desempacotada (como o AniketosHEN CreateUIColor). */
static void *make_uicolor(float r, float g, float b, float a) {
    MonoClass *c = g_mono.class_from_name(g_pui_image,
                                          "Sce.PlayStation.PUI", "UIColor");
    if (!c) return NULL;
    MonoObject *boxed = g_mono.object_new(g_domain, c);
    if (!boxed) return NULL;
    void *inst = g_mono.object_unbox(boxed);
    if (!inst) inst = boxed;
    MonoMethod *ctor = g_mono.class_get_method_from_name(c, ".ctor", 4);
    if (!ctor) return NULL;
    if (g_mono.compile_method) g_mono.compile_method(ctor);
    void *args[4];
    args[0] = &r; args[1] = &g; args[2] = &b; args[3] = &a;
    MonoObject *exc = NULL;
    g_mono.runtime_invoke(ctor, inst, args, &exc);
    if (exc) return NULL;
    return inst;
}

/* Hook de Application.Update: chama o original (trampolim) e depois
 * reconcilia a legenda a partir do IPC. Corre na thread de UI. */
/* ---------- cartao do QR (ver screen_card.h) ---------- */

static const char *card_int(const char *p, int *out) {
    int v = 0;
    while (*p == ' ') p++;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    *out = v;
    return p;
}

static const char *card_color(const char *p, float c[4]) {
    while (*p == ' ') p++;
    for (int i = 0; i < 4; i++) {
        int v = 0;
        for (int k = 0; k < 2 && *p; k++, p++)
            v = v * 16 + (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
        c[i] = v / 255.0f;
    }
    return p;
}

static void *card_panel(MonoClass *klass, int x, int y, int w, int h,
                        const float c[4]) {
    MonoObject *o = g_mono.object_new(g_domain, klass);
    if (!o || construct_object(klass, o) != 0) return NULL;
    set_prop_float(o, klass, "X", (float)x);
    set_prop_float(o, klass, "Y", (float)y);
    set_prop_float(o, klass, "Width", (float)w);
    set_prop_float(o, klass, "Height", (float)h);
    void *col = make_uicolor(c[0], c[1], c[2], c[3]);
    if (col) set_prop_obj(o, klass, "BackgroundColor", col);
    return o;
}

static void build_card(void *root_widget) {
    static char data[24000];
    char path[320];
    snprintf(path, sizeof(path), "%s_card", SHELLUI_IPC_READY_PATH);
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t len = fread(data, 1, sizeof(data) - 1, f);
    fclose(f);
    data[len] = '\0';

    MonoClass *panel_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Panel");
    MonoClass *label_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Label");
    MonoClass *widget_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Widget");
    if (!panel_klass || !label_klass || !widget_klass) return;
    MonoMethod *append = g_mono.class_get_method_from_name(widget_klass, "AppendChild", 1);
    if (!append) return;

    void *card = NULL;
    write_stage("card: construir");
    for (char *line = data; *line;) {
        char *end = line;
        while (*end && *end != '\n') end++;
        char next = *end;
        *end = '\0';
        char type = *line;
        const char *p = line + 1;
        int x, y, w, h, align;
        float c[4];
        void *child = NULL;
        p = card_int(p, &x);
        p = card_int(p, &y);
        p = card_int(p, &w);
        p = card_int(p, &h); /* altura, ou tamanho da letra no texto */
        if (type == 'C') {
            const float clear[4] = {0, 0, 0, 0};
            card = card_panel(panel_klass, x, y, w, h, clear);
            if (!card) return;
            g_card_x = (float)x;
            set_prop_float(card, panel_klass, "X", CARD_HIDDEN_X);
            g_card_handle = g_mono.gchandle_new(card, 1);
        } else if (type == 'R' && card) {
            card_color(p, c);
            child = card_panel(panel_klass, x, y, w, h, c);
        } else if (type == 'T' && card) {
            p = card_int(p, &align);
            p = card_color(p, c);
            while (*p == ' ') p++;
            MonoObject *l = g_mono.object_new(g_domain, label_klass);
            if (l && construct_object(label_klass, l) == 0) {
                set_prop_string(l, label_klass, "Text", p);
                void *font = make_uifont(h, 1, h > 30 ? 900 : 400);
                if (font) set_prop_obj(l, label_klass, "Font", font);
                void *col = make_uicolor(c[0], c[1], c[2], c[3]);
                if (col) set_prop_obj(l, label_klass, "TextColor", col);
                set_prop_int(l, label_klass, "HorizontalAlignment", align);
                set_prop_float(l, label_klass, "X", (float)x);
                set_prop_float(l, label_klass, "Y", (float)y);
                set_prop_float(l, label_klass, "Width", (float)w);
                set_prop_bool(l, label_klass, "FitWidthToText", 0);
                set_prop_bool(l, label_klass, "FitHeightToText", 1);
                child = l;
            }
        }
        if (child) {
            void *arg[1] = {child};
            MonoObject *exc = NULL;
            g_mono.runtime_invoke(append, card, arg, &exc);
        }
        line = next ? end + 1 : end;
    }
    if (card) {
        void *arg[1] = {card};
        MonoObject *exc = NULL;
        g_mono.runtime_invoke(append, root_widget, arg, &exc);
        if (exc) g_card_handle = 0;
    }
    write_stage("card: ok");
}

static void show_card(int on) {
    if (!g_card_handle || on == g_card_on) return;
    void *card = g_mono.gchandle_get_target(g_card_handle);
    MonoClass *panel_klass = g_panel_klass;
    if (!card || !panel_klass) return;
    set_prop_float(card, panel_klass, "X", on ? g_card_x : CARD_HIDDEN_X);
    g_card_on = on;
    g_card_ticks = 0;
}

static void show_toast(const char *text, int subs_at_bottom) {
    if (!g_toast_panel || !g_toast_label || !g_panel_klass || !g_label_klass) return;
    void *panel = g_mono.gchandle_get_target(g_toast_panel);
    void *label = g_mono.gchandle_get_target(g_toast_label);
    if (!panel || !label) return;
    int on = text[0] != '\0';
    float rw = g_root_w > 1.0f ? g_root_w : 1920.0f;
    float rh = g_root_h > 1.0f ? g_root_h : 1080.0f;
    if (on) {
        set_prop_string(label, g_label_klass, "Text", text);
        set_prop_float(panel, g_panel_klass, "Y",
                       subs_at_bottom ? rh * 0.04f : rh * 0.90f);
    }
    set_prop_float(panel, g_panel_klass, "X",
                   on ? (rw - TOAST_W) / 2.0f : CARD_HIDDEN_X);
    g_toast_on = on;
    g_toast_ticks = 0;
}

static void build_toast(void *root_widget) {
    MonoClass *panel_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Panel");
    MonoClass *label_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Label");
    MonoClass *widget_klass = g_mono.class_from_name(g_pui_image, "Sce.PlayStation.PUI.UI2", "Widget");
    if (!panel_klass || !label_klass || !widget_klass) return;
    MonoMethod *append = g_mono.class_get_method_from_name(widget_klass, "AppendChild", 1);
    if (!append) return;
    write_stage("toast: construir");
    const float dark[4] = {0.04f, 0.04f, 0.06f, 0.88f};
    void *panel = card_panel(panel_klass, (int)CARD_HIDDEN_X, 40, TOAST_W, TOAST_H, dark);
    MonoObject *label = g_mono.object_new(g_domain, label_klass);
    if (!panel || !label || construct_object(label_klass, label) != 0) return;
    void *font = make_uifont(30, 1, 900);
    if (font) set_prop_obj(label, label_klass, "Font", font);
    void *white = make_uicolor(1.0f, 1.0f, 1.0f, 1.0f);
    if (white) set_prop_obj(label, label_klass, "TextColor", white);
    set_prop_int(label, label_klass, "HorizontalAlignment", 1);
    set_prop_float(label, label_klass, "Y", 14.0f);
    set_prop_float(label, label_klass, "Width", (float)TOAST_W);
    set_prop_bool(label, label_klass, "FitWidthToText", 0);
    set_prop_bool(label, label_klass, "FitHeightToText", 1);
    void *arg[1] = {label};
    MonoObject *exc = NULL;
    g_mono.runtime_invoke(append, panel, arg, &exc);
    if (exc) return;
    g_toast_label = g_mono.gchandle_new(label, 1);
    arg[0] = panel;
    g_mono.runtime_invoke(append, root_widget, arg, &exc);
    if (!exc) g_toast_panel = g_mono.gchandle_new(panel, 1);
    write_stage("toast: ok");
}

/* Lê o cue do IPC e, se mudou, atualiza o texto do Label. Corre tanto
 * no loop da thread do módulo como (se alguma vez usado) no hook. Todas
 * as chamadas Mono aqui são as mesmas que build_widgets já fez com
 * sucesso a partir desta thread. */
static void shellui_update_from_cue(void) {
    ShelluiCue cue;
    if (shellui_ipc_read(&cue) != 0) return;
    if (g_have_cue && shellui_cue_equal(&cue, &g_last_cue)) return;
    g_last_cue = cue;
    g_have_cue = 1;
    if (!g_label_handle || !g_label_klass) return;
    show_card(cue.qr);
    show_toast(cue.toast, cue.position_bottom);
    void *label = g_mono.gchandle_get_target(g_label_handle);
    if (!label) return;
    void *panel = (g_panel_handle && g_panel_klass)
                      ? g_mono.gchandle_get_target(g_panel_handle) : NULL;
    int show = cue.visible && cue.text[0] != '\0';

    /* ESTILO EM TEMPO REAL (vindo do browser via IPC). Só se refaz o
     * trabalho Mono quando o valor muda (guardas g_ap_*). */
    void *fx[SUBLAYER_FX];
    for (int i = 0; i < SUBLAYER_FX; i++)
        fx[i] = g_fx_handles[i] ? g_mono.gchandle_get_target(g_fx_handles[i]) : NULL;

    /* Tamanho e peso.
     * 29 dez 2026: removido o bit de "italico" do argumento style do
     * UIFont (style=2) — nenhum dos overlays PS5 consultados
     * (AniketosHEN incluido) alguma vez usa esse bit; so usam 0
     * (normal) ou 1 (negrito). Nunca teve efeito confirmado, so nao
     * fazia nada — por isso o utilizador o via como quebrado. O
     * "style" fica reduzido ao que esta de facto verificado: 1 =
     * negrito quando o peso pedido e >=700 (so 400 ou 900 chegam
     * aqui agora; ver config.h), 0 caso contrario. */
    int relayout = 0;
    if (cue.font_size != g_ap_font || cue.font_weight != g_ap_weight) {
        int fstyle = cue.font_weight >= 700 ? 1 : 0;
        void *f = make_uifont(cue.font_size, fstyle, cue.font_weight);
        if (f) {
            set_prop_obj(label, g_label_klass, "Font", f);
            for (int i = 0; i < SUBLAYER_FX; i++)
                {
                    /* um UIFont novo por Label (struct boxed) */
                    void *ff = fx[i] ? make_uifont(cue.font_size, fstyle, cue.font_weight) : NULL;
                    if (ff) set_prop_obj(fx[i], g_label_klass, "Font", ff);
                }
            g_ap_font = cue.font_size; g_ap_weight = cue.font_weight;
            relayout = 1;
        }
    }
    /* Deslocamento das copias (contorno/sombra), proporcional a letra. */
    if (relayout || cue.text_effect != g_ap_effect) {
        static const float dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
        static const float dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
        float d = cue.font_size / 20.0f;
        if (d < 2.0f) d = 2.0f;
        for (int i = 0; i < SUBLAYER_FX; i++) {
            if (!fx[i]) continue;
            float x = i < 8 ? dx[i] * d : 2.0f * d;
            float y = i < 8 ? dy[i] * d : 2.0f * d;
            set_prop_float(fx[i], g_label_klass, "X", x);
            set_prop_float(fx[i], g_label_klass, "Y", y);
        }
        g_ap_effect = cue.text_effect;
    }
    /* Cor do texto (#RRGGBB → RGB 0..1, sem sscanf). */
    if (strncmp(cue.text_color, g_ap_color, sizeof(g_ap_color)) != 0) {
        float r = 1, g = 1, b = 1;
        const char *h = cue.text_color;
        if (h[0] == '#') {
            int v[6]; int ok = 1;
            for (int i = 0; i < 6; i++) {
                char ch = h[1 + i];
                if (ch >= '0' && ch <= '9') v[i] = ch - '0';
                else if (ch >= 'a' && ch <= 'f') v[i] = ch - 'a' + 10;
                else if (ch >= 'A' && ch <= 'F') v[i] = ch - 'A' + 10;
                else { ok = 0; break; }
            }
            if (ok) { r = (v[0] * 16 + v[1]) / 255.0f;
                      g = (v[2] * 16 + v[3]) / 255.0f;
                      b = (v[4] * 16 + v[5]) / 255.0f; }
        }
        void *c = make_uicolor(r, g, b, 1.0f);
        if (c) { set_prop_obj(label, g_label_klass, "TextColor", c);
                 snprintf(g_ap_color, sizeof(g_ap_color), "%s", cue.text_color); }
    }
    /* Posição/margem: mover a faixa (Panel Y) conforme em baixo/cima. A
     * faixa so cresce quando duas linhas deixam de caber nos 12%. */
    if (panel && g_root_h > 1.0f &&
        (relayout || cue.margin_bottom != g_ap_margin ||
         cue.position_bottom != g_ap_pos)) {
        float ph = g_root_h * 0.12f;
        float need = cue.font_size * 2.5f + 8.0f;
        if (need > ph) ph = need;
        float py = cue.position_bottom
                       ? (g_root_h - ph - (float)cue.margin_bottom)
                       : (float)cue.margin_bottom;
        set_prop_float(panel, g_panel_klass, "Height", ph);
        set_prop_float(panel, g_panel_klass, "Y", py);
        g_ap_margin = cue.margin_bottom; g_ap_pos = cue.position_bottom;
    }

    /* Texto da legenda. */
    for (int i = 0; i < SUBLAYER_FX; i++) {
        if (!fx[i]) continue;
        int on = i < 8 ? (cue.text_effect == 1 || cue.text_effect == 3)
                       : (cue.text_effect == 2 || cue.text_effect == 3);
        set_prop_string(fx[i], g_label_klass, "Text", (show && on) ? cue.text : "");
    }
    set_prop_string(label, g_label_klass, "Text", show ? cue.text : "");

    /* Faixa de fundo: alpha = box_opacity quando há legenda E box_enabled;
     * senão transparente. (O utilizador pode desligar o fundo no browser.) */
    if (panel) {
        float alpha = (show && cue.box_enabled) ? cue.box_opacity / 100.0f : 0.0f;
        void *bg = make_uicolor(0.0f, 0.0f, 0.0f, alpha);
        if (bg) set_prop_obj(panel, g_panel_klass, "BackgroundColor", bg);
    }
}

static int build_widgets_text(void *root_widget, const char *text); /* fwd */
static void *scene_root(const char *scene_name);  /* fwd */

/* Detour de Sce.PlayStation.PUI.Application.Update — CORRE NA THREAD DE UI.
 *
 * Application.Update é um método de INSTÂNCIA: recebe o `this` (o objeto
 * Application) em RDI. O hook TEM de preservar esse `this` e passá-lo ao
 * original, senão o Update original corre com um `this` lixo e REBENTA a
 * consola (foi exatamente o crash que levou a abandonar o detour). Por
 * isso recebemos `void *thiz` (RDI) e chamamos orig(thiz).
 *
 * É aqui — na thread de UI, o único sítio onde o .ctor dos widgets do PUI
 * não lança exceção — que construímos os widgets (uma vez) e, depois,
 * atualizamos o texto da legenda a cada frame. */
static int g_built = 0;
static void shellui_on_update(void *thiz) {
    /* 1) Correr o Update original primeiro, com o `this` intacto. */
    if (g_update_trampoline) {
        void (*orig)(void *) = (void (*)(void *))g_update_trampoline;
        orig(thiz);
    }
    /* 2) Primeira passagem: construir os widgets AQUI, na thread de UI.
     * Só uma vez (guarda g_built).
     *
     * EXPERIÊNCIA DE VISIBILIDADE: já provámos que na cena "Game" os
     * widgets se constroem e entram na árvore SEM erro (diag tudo a 0),
     * mas nada aparece por cima do vídeo do media player — ou seja, o
     * plano GUI da cena Game fica POR BAIXO do plano de vídeo. Por isso
     * construímos a faixa em CADA cena que resolver (Home/Game/Media),
     * com texto distinto ("SubLayer H/G/M"), para VER qual delas compõe
     * por cima do vídeo. A que aparecer é a cena certa; as outras ficam
     * escondidas, sem fazer mal. */
    if (!g_built) {
        g_built = 1; /* marcar já, para não reentrar se build_widgets ceder */
        /* A build que MOSTROU legendas construía em TODAS as cenas que
         * resolvem e ATUALIZAVA a ÚLTIMA (g_*_handle = última construída).
         * Essa última, na prática, foi a que RE-DESENHA as atualizações de
         * texto (as legendas mudavam com as falas). A "TopMenu" sozinha
         * desenha o texto inicial mas NÃO re-desenha as atualizações. Por
         * isso voltamos a construir em todas (texto VAZIO → sem marcadores
         * fixos à vista) e atualizamos só a última, replicando o que
         * funcionou, mas sem os rótulos "SubLayer: ...". */
        static const char *cands[] = {
            "Game", "TopMenu", "ShellApp", "Home", "HomeTopNav", "Media",
            "SystemOverlay", "Overlay", "Notification", "ControlCenter",
            "QuickMenu", "BigPlayer", "Player", "VideoPlayer", "MediaPlayer",
            "Foreground", "Top", "SystemApp", "Spa" };
        int ncand = (int)(sizeof(cands) / sizeof(cands[0]));
        char res[360]; int rl = 0;
        rl += snprintf(res + rl, sizeof(res) - rl, "resolved:");
        int built_any = 0;
        void *last_root = NULL;
        for (int i = 0; i < ncand && rl < (int)sizeof(res) - 32; i++) {
            void *r = scene_root(cands[i]);
            if (!r) continue;
            rl += snprintf(res + rl, sizeof(res) - rl, " %s", cands[i]);
            /* texto vazio: sem rótulo fixo; g_*_handle fica na última. */
            if (build_widgets_text(r, "") == 0) { built_any = 1; last_root = r; }
        }
        {
            char path[320];
            snprintf(path, sizeof(path), "%s_scenes", SHELLUI_IPC_READY_PATH);
            FILE *f = fopen(path, "w");
            if (f) { fprintf(f, "%s\n", res); fclose(f); }
        }
        if (last_root) {
            build_card(last_root);
            build_toast(last_root);
        }
        if (built_any) write_ready();
        else write_failed("hook: nenhuma cena resolveu/construiu na UI");
        return;
    }
    /* 3) Frames seguintes: atualizar o texto da legenda a partir do IPC,
     * mas só ~10x/seg (não a cada frame — ler o ficheiro a 60 fps na thread
     * de UI seria IO a mais). ~6 frames @60fps ≈ 0,1 s. */
    static unsigned int tick = 0;
    if ((++tick % 6u) == 0u) {
        /* Rede de seguranca: se o payload parar, o cartao nao fica preso. */
        if (g_card_on && ++g_card_ticks > 240) show_card(0);
        if (g_toast_on && ++g_toast_ticks > 80) show_toast("", 1);
        shellui_update_from_cue();
    }
}

/* Constrói Panel + Label na raiz indicada, com o texto dado. 0 se ok. */
static int build_widgets_text(void *root_widget, const char *text) {
    if (!root_widget || !g_pui_image) return -1;
    write_stage("bw: class_from_name Panel/Label");
    MonoClass *panel_klass = g_mono.class_from_name(
        g_pui_image, "Sce.PlayStation.PUI.UI2", "Panel");
    MonoClass *label_klass = g_mono.class_from_name(
        g_pui_image, "Sce.PlayStation.PUI.UI2", "Label");
    if (!panel_klass || !label_klass) return -1;
    write_stage("bw: object_new");
    MonoObject *panel = g_mono.object_new(g_domain, panel_klass);
    MonoObject *label = g_mono.object_new(g_domain, label_klass);
    if (!panel || !label) return -1;
    /* Diagnóstico por-propriedade: cada set_prop_* devolve 0/-1 (-1 =
     * exceção Mono engolida). Juntamos tudo e gravamos em <ready>_bwdiag,
     * que o injetor regista. */
    char d[400]; int dl = 0;
#define DIAG(...) do { if (dl < (int)sizeof(d)-1) \
    dl += snprintf(d+dl, sizeof(d)-dl, __VA_ARGS__); } while (0)
    /* scene: 1=Home 2=Game 3=Media (ver shellui_scene.h) */
    DIAG("scene=%d ", (int)g_scene);
    /* CRÍTICO: object_new só ALOCA — é preciso correr o .ctor (uma vez). */
    write_stage("bw: construct");
    DIAG("cpanel=%d ", construct_object(panel_klass, panel));
    DIAG("clabel=%d ", construct_object(label_klass, label));
    /* Ler o tamanho LÓGICO real do RootWidget para posicionar no espaço de
     * coordenadas CERTO (o AniketosHEN faz isto; nós tínhamos 1920x1080
     * fixo — se a raiz for maior/menor, a faixa caía fora do ecrã). */
    write_stage("bw: ler tamanho da raiz");
    MonoClass *widget_klass = g_mono.class_from_name(
        g_pui_image, "Sce.PlayStation.PUI.UI2", "Widget");
    float rw = 0.0f, rh = 0.0f;
    if (widget_klass) {
        get_prop_float(root_widget, widget_klass, "Width", &rw);
        get_prop_float(root_widget, widget_klass, "Height", &rh);
    }
    DIAG("rootW=%d rootH=%d ", (int)rw, (int)rh);
    g_root_w = rw; g_root_h = rh; /* guardar p/ reposicionar em tempo real */
    /* Se a raiz tiver tamanho válido, faixa inferior ao centro relativa a
     * ela; senão, recorrer a 1920x1080. */
    float px, py, pw, ph;
    if (rw > 1.0f && rh > 1.0f) {
        pw = rw * 0.84f; px = rw * 0.08f;
        ph = rh * 0.12f; py = rh * 0.80f;
    } else {
        px = 160.0f; py = 880.0f; pw = 1600.0f; ph = 140.0f;
    }
    write_stage("bw: props Panel");
    DIAG("pName=%d ", set_prop_string(panel, panel_klass, "Name", "SubLayerPanel"));
    DIAG("pX=%d ", set_prop_float(panel, panel_klass, "X", px));
    DIAG("pY=%d ", set_prop_float(panel, panel_klass, "Y", py));
    DIAG("pW=%d ", set_prop_float(panel, panel_klass, "Width", pw));
    DIAG("pH=%d ", set_prop_float(panel, panel_klass, "Height", ph));
    /* Fundo TRANSPARENTE à partida (alpha 0): a faixa só fica preta quando
     * houver legenda (shellui_update_from_cue alterna a opacidade). */
    write_stage("bw: panel BackgroundColor");
    void *bg = make_uicolor(0.0f, 0.0f, 0.0f, 0.0f);
    DIAG("bg=%d pBg=%d ", bg != NULL,
         bg ? set_prop_obj(panel, panel_klass, "BackgroundColor", bg) : -2);
    write_stage("bw: props Label");
    DIAG("lName=%d ", set_prop_string(label, label_klass, "Name", "SubLayerLabel"));
    DIAG("lText=%d ", set_prop_string(label, label_klass, "Text", text));
    DIAG("lHA=%d ", set_prop_int(label, label_klass, "HorizontalAlignment", 1));
    DIAG("lVA=%d ", set_prop_int(label, label_klass, "VerticalAlignment", 1));
    write_stage("bw: make_uifont");
    void *font = make_uifont(48, 1, 900);
    DIAG("font=%d lFont=%d ", font != NULL,
         font ? set_prop_obj(label, label_klass, "Font", font) : -2);
    write_stage("bw: make_uicolor");
    void *white = make_uicolor(1.0f, 1.0f, 1.0f, 1.0f);
    DIAG("white=%d lTC=%d ", white != NULL,
         white ? set_prop_obj(label, label_klass, "TextColor", white) : -2);
    DIAG("lW=%d ", set_prop_float(label, label_klass, "Width", pw));
    DIAG("lFW=%d ", set_prop_bool(label, label_klass, "FitWidthToText", 0));
    DIAG("lFH=%d ", set_prop_bool(label, label_klass, "FitHeightToText", 1));
    DIAG("lML=%d ", set_prop_int(label, label_klass, "MaxLineCount", 2));
    /* Anexar: Panel à raiz, Label ao Panel. (widget_klass já resolvido
     * acima, ao ler o tamanho da raiz.) */
    write_stage("bw: AppendChild");
    MonoMethod *append = widget_klass
        ? g_mono.class_get_method_from_name(widget_klass, "AppendChild", 1)
        : NULL;
    DIAG("append=%d ", append != NULL);
    if (append) {
        void *a1[1];
        MonoObject *exc = NULL;
        a1[0] = panel;
        g_mono.runtime_invoke(append, root_widget, a1, &exc);
        DIAG("addPanel=%d ", exc ? -1 : 0);
        /* Copias a preto primeiro, para ficarem por baixo do texto. */
        for (int i = 0; i < SUBLAYER_FX; i++) {
            g_fx_handles[i] = 0;
            MonoObject *c = g_mono.object_new(g_domain, label_klass);
            if (!c || construct_object(label_klass, c) != 0) continue;
            set_prop_string(c, label_klass, "Text", "");
            set_prop_int(c, label_klass, "HorizontalAlignment", 1);
            set_prop_int(c, label_klass, "VerticalAlignment", 1);
            void *cf = make_uifont(48, 1, 900);
            if (cf) set_prop_obj(c, label_klass, "Font", cf);
            void *black = make_uicolor(0.0f, 0.0f, 0.0f, 1.0f);
            if (black) set_prop_obj(c, label_klass, "TextColor", black);
            set_prop_float(c, label_klass, "Width", pw);
            set_prop_bool(c, label_klass, "FitWidthToText", 0);
            set_prop_bool(c, label_klass, "FitHeightToText", 1);
            set_prop_int(c, label_klass, "MaxLineCount", 2);
            a1[0] = c;
            exc = NULL;
            g_mono.runtime_invoke(append, panel, a1, &exc);
            if (!exc) g_fx_handles[i] = g_mono.gchandle_new(c, 1);
        }
        a1[0] = label;
        exc = NULL;
        g_mono.runtime_invoke(append, panel, a1, &exc);
        DIAG("addLabel=%d ", exc ? -1 : 0);
    }
    g_panel_handle = g_mono.gchandle_new(panel, 1);
    g_label_handle = g_mono.gchandle_new(label, 1);
    g_label_klass = label_klass;
    g_panel_klass = panel_klass;
#undef DIAG
    /* Gravar o diagnóstico para o injetor o ler. */
    {
        char path[320];
        snprintf(path, sizeof(path), "%s_bwdiag", SHELLUI_IPC_READY_PATH);
        FILE *f = fopen(path, "w");
        if (f) { fprintf(f, "%s\n", d); fclose(f); }
    }
    return (g_panel_handle && g_label_handle) ? 0 : -1;
}

/* Resolve a raiz da cena (RootWidget) para o nome dado.
 * Correções (via AniketosHEN prx.cpp/prx_overlay.cpp, comprovado):
 *  - LayerManager vive em "Sce.Vsh.ShellUI.AppSystem" (imagem
 *    AppSystem.dll), NÃO em Sce.PlayStation.PUI;
 *  - a classe Scene vive no namespace "Sce.PlayStation.PUI.UI2", NÃO
 *    em "Sce.PlayStation.PUI";
 *  - FindContainerSceneByPath é estático (invoke com obj=NULL) e aceita
 *    "Game" (overlay sobre jogo/vídeo), "Home", etc. */
static void *scene_root(const char *scene_name) {
    if (!g_pui_image || !g_appsystem_image || !scene_name) return NULL;
    MonoClass *lm = g_mono.class_from_name(
        g_appsystem_image, "Sce.Vsh.ShellUI.AppSystem", "LayerManager");
    if (!lm) return NULL;
    MonoMethod *find = g_mono.class_get_method_from_name(
        lm, "FindContainerSceneByPath", 1);
    if (!find) return NULL;
    MonoString *path = g_mono.string_new(g_domain, scene_name);
    if (!path) return NULL;
    void *args[1];
    args[0] = path;
    MonoObject *exc = NULL;
    MonoObject *scene =
        g_mono.runtime_invoke(find, NULL, args, &exc);
    if (!scene || exc) return NULL;
    MonoClass *scene_klass = g_mono.class_from_name(
        g_pui_image, "Sce.PlayStation.PUI.UI2", "Scene");
    if (!scene_klass) return NULL;
    MonoProperty *root_prop = g_mono.class_get_property_from_name(
        scene_klass, "RootWidget");
    if (!root_prop) return NULL;
    /* Ler a propriedade via mono_property_get_value (import do módulo). */
    MonoObject *root = NULL;
    exc = NULL;
    void *val = mono_property_get_value(root_prop, scene, NULL, &exc);
    (void)root;
    return val;
}

/* Instala o detour em Application.Update. Devolve 0 se ok. */
static int install_update_hook(void) {
    write_stage("hook: class Application");
    MonoClass *app = g_mono.class_from_name(
        g_pui_image, "Sce.PlayStation.PUI", "Application");
    if (!app) { write_failed("hook: classe Application nao encontrada"); return -1; }
    write_stage("hook: method Update");
    MonoMethod *update = g_mono.class_get_method_from_name(app, "Update", 0);
    if (!update) { write_failed("hook: metodo Update/0 nao encontrado"); return -1; }
    write_stage("hook: compile_method Update");
    void *target = g_mono.compile_method(update);
    if (!target) { write_failed("hook: compile_method devolveu 0"); return -1; }
    /* IMPORTANTE: as páginas de código JIT desta consola são provavelmente
     * execute-only (W^X): LER o prólogo com memcpy ANTES de mprotect
     * falhava (crash em "hook: ler prologo"). Por isso tornamos já a página
     * do alvo R+W+X ANTES de a ler. 0x2000 cobre o caso de o alvo estar
     * perto do fim da página. */
    write_stage("hook: mprotect alvo RWX (antes de ler)");
    intptr_t page = (intptr_t)target & ~0xFFFULL;
    if (sceKernelMprotect((void *)page, 0x2000,
                          SUBOV_PROT_READ | SUBOV_PROT_WRITE | SUBOV_PROT_EXEC) != 0)
        { write_failed("hook: mprotect alvo (pre-leitura) falhou"); return -1; }
    write_stage("hook: ler prologo (memcpy do codigo JIT)");
    unsigned char orig[16];
    memcpy(orig, target, sizeof(orig));
    /* SEMPRE gravar os 16 bytes do prólogo num marcador dedicado
     * (_hookdiag), que o injetor regista mesmo em falha. Assim vejo o
     * prólogo real do Application.Update e posso estender o descodificador
     * (ou construir o jmp à medida). Não é sobrescrito pelo _failed. */
    {
        char hd[160];
        snprintf(hd, sizeof(hd),
                 "update prologue: %02x %02x %02x %02x %02x %02x %02x %02x "
                 "%02x %02x %02x %02x %02x %02x %02x %02x",
                 orig[0], orig[1], orig[2], orig[3], orig[4], orig[5],
                 orig[6], orig[7], orig[8], orig[9], orig[10], orig[11],
                 orig[12], orig[13], orig[14], orig[15]);
        char path[320];
        snprintf(path, sizeof(path), "%s_hookdiag", SHELLUI_IPC_READY_PATH);
        FILE *f = fopen(path, "w");
        if (f) { fprintf(f, "%s\n", hd); fclose(f); }
    }
    write_stage("hook: decodificar prologo");
    int plen = shellui_detour_prologue_len(orig, sizeof(orig));
    if (plen <= 0) {
        write_failed("hook: prologo nao reconhecido (ver _hookdiag)");
        return -1; /* prólogo não reconhecido: recusar (sem escrita perigosa) */
    }
    /* O trampolim vive logo a seguir ao módulo (memória RWX do
     * próprio ELF); aqui usa-se o buffer estático do módulo. */
    write_stage("hook: construir trampolim");
    int tlen = shellui_detour_build_trampoline(
        (uint64_t)(uintptr_t)target, plen, orig,
        (uint64_t)(uintptr_t)g_trampoline, g_trampoline,
        sizeof(g_trampoline));
    if (tlen <= 0) { write_failed("hook: build_trampoline falhou"); return -1; }
    g_update_trampoline = g_trampoline;

    /* O trampolim (buffer do módulo) foi escrito acima enquanto RW;
     * agora tem de ficar EXECUTÁVEL, senão o salto para lá rebenta. A
     * sua página é exclusiva (g_trampoline alinhado e com página
     * inteira), por isso não afeta outros dados. Usa-se sceKernelMprotect
     * (userland), não kernel_mprotect (kernel-rw, indisponível aqui). */
    write_stage("hook: mprotect trampolim RWX");
    intptr_t tpage = (intptr_t)g_trampoline & ~0xFFFULL;
    if (sceKernelMprotect((void *)tpage, 0x1000,
                          SUBOV_PROT_READ | SUBOV_PROT_WRITE | SUBOV_PROT_EXEC) != 0)
        { write_failed("hook: mprotect trampolim falhou"); return -1; }

    /* A página do alvo já ficou R+W+X acima (antes da leitura do prólogo). */
    write_stage("hook: construir jmp");
    unsigned char jmp[SHELLUI_DETOUR_JMP_SIZE];
    if (shellui_detour_build_jmp((uint64_t)(uintptr_t)target,
                                 (uint64_t)(uintptr_t)shellui_on_update,
                                 jmp) != 0) {
        sceKernelMprotect((void *)page, 0x2000,
                          SUBOV_PROT_READ | SUBOV_PROT_EXEC);
        write_failed("hook: build_jmp falhou (rel32 fora de alcance?)");
        return -1;
    }
    write_stage("hook: escrever jmp no alvo");
    /* 29 dez 2026 (endurecimento): escrever por ordem, não tudo de
     * uma vez. A thread de UI do ShellUI pode, em teoria, estar a
     * chamar Application.Update exatamente agora, noutro núcleo —
     * reescrever os 14 bytes do alvo de um só golpe arrisca deixá-la
     * a buscar instruções a meio de uma escrita incompleta. Os bytes
     * 2..13 (o disp32 a zero e o endereço absoluto de 8 bytes) só são
     * DADOS lidos pela instrução "jmp [rip+0]" depois dela já ter
     * sido executada — escrevê-los primeiro é inofensivo, porque o
     * opcode original (FF 25) ainda lá não está. Só o opcode de 2
     * bytes (offsets 0-1) muda o que a CPU executa; escreve-se por
     * último, como um único mov de 2 bytes (atómico num endereço
     * alinhado a 2), para reduzir ao mínimo a janela em que o alvo
     * fica com bytes parcialmente antigos/novos. Não elimina a
     * concorrência (não há forma de parar as outras threads sem
     * kernel-rw), mas reduz bastante a probabilidade de leitura a
     * meio de instrução. */
    memcpy((unsigned char *)target + 2, jmp + 2, sizeof(jmp) - 2);
    *(volatile uint16_t *)target = *(const uint16_t *)jmp;
    sceKernelMprotect((void *)page, 0x2000, SUBOV_PROT_READ | SUBOV_PROT_EXEC);
    g_hook_installed = 1;
    write_stage("hook: instalado ok");
    return 0;
}

/* Ponto de entrada do módulo (chamado por pthread_create no alvo). */
int main(void) {
    /* Nunca é chamado: o ponto de entrada do ELF é
     * shellui_module_main (ver Makefile, -Wl,-e). Existe só porque
     * o arranque padrão do SDK referencia main. */
    return 0;
}

void *shellui_module_main(void *arg) {
    (void)arg;
    write_stage("entry");
    memset(&g_last_cue, 0, sizeof(g_last_cue));
    g_last_cue = shellui_cue_default();

    write_stage("antes mono_resolve_all");
    if (!mono_resolve_all()) {
        write_failed("mono symbols nao resolveram");
        return NULL;
    }
    write_stage("mono resolvido; antes get_root_domain");
    g_domain = g_mono.get_root_domain();
    if (!g_domain) {
        write_failed("sem root domain");
        return NULL;
    }
    write_stage("root domain ok; thread_attach");
    g_mono.thread_attach(g_domain);
    MonoAssembly *pui = g_mono.domain_assembly_open(
        g_domain, "/system_ex/common_ex/lib/Sce.PlayStation.PUI.dll");
    if (!pui) {
        write_failed("PUI.dll nao abriu");
        return NULL;
    }
    g_pui_image = g_mono.assembly_get_image(pui);
    if (!g_pui_image) {
        write_failed("sem imagem PUI");
        return NULL;
    }
    /* Abrir também a AppSystem.dll — é lá que vive o LayerManager que
     * dá acesso às cenas (ver scene_root). */
    MonoAssembly *appsys = g_mono.domain_assembly_open(
        g_domain, "/system_ex/common_ex/lib/Sce.Vsh.ShellUI.AppSystem.dll");
    if (!appsys) {
        write_failed("AppSystem.dll nao abriu");
        return NULL;
    }
    g_appsystem_image = g_mono.assembly_get_image(appsys);
    if (!g_appsystem_image) {
        write_failed("sem imagem AppSystem");
        return NULL;
    }
    write_stage("PUI+AppSystem ok; a instalar hook de Update");
    /* NÃO construímos os widgets aqui (nesta thread trabalhadora): o .ctor
     * dos widgets do PUI LANÇA exceção fora da thread de UI (diagnóstico
     * confirmou cpanel=-1/clabel=-1 e, em cadeia, addPanel=-1 — o Panel
     * nunca entrava na cena). O AniketosHEN constrói o overlay DENTRO de um
     * hook ao Application.Update, ou seja, NA THREAD DE UI. Fazemos o mesmo:
     * instalamos o detour e é o hook (shellui_on_update) que resolve a cena
     * e constrói os widgets, na thread certa, e depois assina o ready. */
    if (install_update_hook() != 0) {
        write_failed("hook de Application.Update nao instalou (prologo nao "
                     "reconhecido ou mprotect falhou)");
        return NULL;
    }
    write_stage("hook instalado; a aguardar 1ª passagem na thread de UI");

    /* Manter a thread viva (o hook vive na memória do módulo, que persiste;
     * mas não custa nada ficar aqui). O ready é assinado pelo hook na 1ª
     * passagem, depois de construir os widgets na thread de UI. */
    for (;;) {
        usleep(500 * 1000);
    }
    return NULL;
}

#endif /* SUBLAYER_PS5 */
