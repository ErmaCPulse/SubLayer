/* SubLayer / SubLayer — injeção do módulo no SceShellUI.
 *
 * Mecanismo (verificado no código aberto do AniketosHEN e do
 * fps-monitor-panel; implementação escrita de raiz, com primitivas
 * do ps5-payload-sdk — NÃO é cópia dos ficheiros deles):
 *   1. encontrar o PID do SceShellUI;
 *   2. ptrace attach (com espera pelo stop do processo);
 *   3. resolver malloc e pthread_create DENTRO do alvo, por NID
 *      (kernel_dynlib_resolve + nid_encode do SDK);
 *   4. chamar malloc remotamente (via manipulação de registos
 *      ptrace) para reservar memória no alvo;
 *   5. carregar o ELF do módulo (PT_LOAD + relocações
 *      R_X86_64_RELATIVE) nessa memória, com kernel_proc_copyin;
 *   6. correr um stager remoto que chama pthread_create(entry) e
 *      termina com int3; esperar pelo SIGTRAP;
 *   7. ptrace detach e repor a authid original.
 *
 * Guarda anti-crash: o módulo escreve um marcador "ready" quando
 * arranca com sucesso. Se 3 injeções seguidas falharem (sem marcador),
 * o injetor recusa-se a tentar outra vez nesta sessão — é o mesmo
 * limite que o fps-monitor/Aniketos usam para não rebentar o ShellUI
 * em loop.
 *
 * GARANTIA DE RETOMA (correção do kernel panic de 27 dez 2026,
 * 23h40): o PT_ATTACH pode parar o alvo mesmo devolvendo erro — o
 * log do 6.º teste provou-o (1.ª tentativa errno 2, seguintes
 * EEXIST, ShellUI parado até o payload sair). Por isso:
 *  - em QUALQUER falha de attach, faz-se sempre um detach de
 *    recurso (só o tracer pode fazer detach — sem efeitos se não
 *    formos nós); se falhar com EEXIST, tenta-se detach + novo
 *    attach, uma vez;
 *  - o waitpid a seguir ao attach tem timeout de 2 s;
 *  - o detach acontece IMEDIATAMENTE a seguir ao stager, ANTES da
 *    espera (até 5 s) pelo ready — o alvo tem de correr para o
 *    módulo arrancar. Nunca se sai daqui com o alvo parado por nós.
 *  - a injeção corre UMA VEZ no arranque (ov_try_inject_startup),
 *    nunca a meio da reprodução.
 *
 * O ELF do módulo vem embutido no payload principal
 * (shellui_module_embedded.h, gerado pelo Makefile a partir de
 * build/ps5/sublayer_shellui.elf). Sem ele, a injeção não arranca.
 *
 * TUDO aqui é "por testar na consola": a injeção remota, o stager,
 * a resolução por NID e o carregador ELF nunca correram numa PS5.
 * Cada passo falha em voz alta (log + -1) em vez de fingir sucesso.
 * NUNCA se escreve na memória do alvo sem o processo parado por
 * ptrace, e nunca se inventa um endereço.
 *
 * Código novo, escrito de raiz para o SubLayer. GPL-3.0.
 */
#ifndef SUBLAYER_SHELLUI_INJECT_H
#define SUBLAYER_SHELLUI_INJECT_H

/* Nº máximo de tentativas de injeção falhadas seguidas por sessão. */
#define SHELLUI_INJECT_MAX_FAILURES 3

/* Estado do injetor. */
typedef struct {
    int attempts;          /* tentativas nesta sessão */
    int consecutive_failures;
    int injected;          /* 1 se o módulo sinalizou ready */
    int shellui_pid;
    char last_error[256];
} ShelluiInjectState;

void shellui_inject_state_init(ShelluiInjectState *st);

/* Tenta UMA injeção do módulo no SceShellUI. Devolve 0 se o módulo
 * sinalizou ready, -1 em erro (ver st->last_error). Não faz retry:
 * o chamador decide se volta a tentar (respeitando
 * SHELLUI_INJECT_MAX_FAILURES). */
int shellui_inject_once(ShelluiInjectState *st);

/* 1 se o marcador ready do módulo existe, 0 se não. */
int shellui_inject_ready(void);

/* Tamanho do ELF do módulo embutido (0 se não houver módulo
 * embutido — nesse caso shellui_inject_once() recusa-se). */
unsigned long shellui_module_embedded_size(void);

#endif /* SUBLAYER_SHELLUI_INJECT_H */
