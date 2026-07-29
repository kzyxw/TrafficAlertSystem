#pragma once
#include <tchar.h>
#include <windows.h>

#define TAM 200
#define NUM_PLACAR 20
#define BUFFERSIZE 512

#define MSG_LIGAR 1
#define MSG_DESLIGAR 2
#define MSG_FIM_ALERTA 3
#define MSG_NOVO_ALERTA 4
#define MSG_CANCELAR_ALERTA 5
#define MSG_ENCERRAR 6
#define MSG_ATRIBUIR_ID 7

typedef struct {
  BYTE tipo; // 1 ligar, 2 desligar, 3 fim do alerta, 5 cancelar, 6 encerrar
} MSG_CMD;

typedef struct {
  BYTE tipo; // 4 novo alerta
  TCHAR msg[140];
  DWORD duracao;
} MSG_ALERTA;

typedef struct {
  BYTE tipo; // 7 atribuir identificador
  DWORD identificador;
} MSG_ID;

// Estrutura de memória partilhada
typedef struct {
  struct {
    DWORD identificador, duracao;
    TCHAR msg[140];
  } placar[NUM_PLACAR];
  BOOL desligar;
} SHM_ALERTA;