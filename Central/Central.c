#include "../Protocol.h"
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <tchar.h>
#include <windows.h>

#define TAM 200
#define NUM_PLACAR 20
#define PIPENAME _T("\\\\.\\pipe\\")
#define BUFFERSIZE 512

// Globais para partilha de informação com Monitores (SHM e Sincronização)
HANDLE hMutexSync = NULL;
HANDLE hEventSync = NULL;
HANDLE hMapFile = NULL;
SHM_ALERTA* pBufShm = NULL;

void RemoverAlertaSHM(int idx) {
  if (hMutexSync != NULL) {
    WaitForSingleObject(hMutexSync, INFINITE);
    if (pBufShm != NULL) {
      pBufShm->placar[idx].identificador = 0;
      pBufShm->placar[idx].duracao = 0;
      ZeroMemory(pBufShm->placar[idx].msg, sizeof(pBufShm->placar[idx].msg));
    }
    ReleaseMutex(hMutexSync);
  }
  if (hEventSync != NULL) {
    SetEvent(hEventSync);
    ResetEvent(hEventSync);
  }
}

void AdicionarAlertaSHM(int idx, DWORD identificador, DWORD duracao, const TCHAR* msg) {
  if (hMutexSync != NULL) {
    WaitForSingleObject(hMutexSync, INFINITE);
    if (pBufShm != NULL) {
      pBufShm->placar[idx].identificador = identificador;
      pBufShm->placar[idx].duracao = duracao;
      _tcscpy_s(pBufShm->placar[idx].msg, 140, msg);
    }
    ReleaseMutex(hMutexSync);
  }
  if (hEventSync != NULL) {
    SetEvent(hEventSync);
    ResetEvent(hEventSync);
  }
}

typedef struct {
  DWORD identificador;
  HANDLE hpipe;
  BOOL alertaAtivo;
  OVERLAPPED ovRead;
  HANDLE ReadReady;
  OVERLAPPED ovWrite;
  HANDLE WriteReady;
} Placar;

typedef struct {
  Placar placares[NUM_PLACAR];
  HANDLE hMutex;

  TCHAR pipeName[TAM];
  BOOL continuar;
  HANDLE hEventoContinuar;
} dataPlacares;

// thread para enviar pedidos no pipe
// thread para receber respostas no pipe
// thread para abrir cada pipe

DWORD WINAPI ThreadPipe(LPVOID dados) {
  dataPlacares *data = (dataPlacares *)dados;
  DWORD id = 0;
  HANDLE hPipe = INVALID_HANDLE_VALUE;

  while (data->continuar) {

    hPipe = CreateNamedPipe(
        data->pipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, NUM_PLACAR,
        sizeof(BUFFERSIZE), sizeof(BUFFERSIZE), 0, NULL);

    // fica parado a espera de uma ligacao
    if (!ConnectNamedPipe(hPipe, NULL)) {
      _tprintf_s(_T("[ERRO] Ligação ao leitor! (ConnectNamedPipe)\n"));

      exit(-1);
    }

    // entra na lista de placares com mutex
    WaitForSingleObject(data->hMutex, INFINITE);

    for (int i = 0; i < NUM_PLACAR; i++) {
      if (data->placares[i].hpipe == INVALID_HANDLE_VALUE) {
        data->placares[i].identificador = ++id;
        data->placares[i].hpipe = hPipe;
        data->placares[i].alertaAtivo = FALSE;

        ZeroMemory(&data->placares[i].ovRead, sizeof(OVERLAPPED));
        data->placares[i].ovRead.hEvent = data->placares[i].ReadReady;

        MSG_ID msgResp;
        msgResp.tipo = MSG_ATRIBUIR_ID;
        msgResp.identificador = data->placares[i].identificador;
        DWORD bytesEscritos;
        WriteFile(hPipe, &msgResp, sizeof(MSG_ID), &bytesEscritos, NULL);

        _tprintf_s(_T("Novo placar ligado com o ID: %d\n"),
                   data->placares[i].identificador);

        break;
      }
    }
    ReleaseMutex(data->hMutex);
  }

  CloseHandle(hPipe);
  return 0;
}

// Thread dedicada a ler mensagens de todos os placares ligados (Overlapped I/O)
DWORD WINAPI ThreadLerPlacares(LPVOID dados) {
  dataPlacares *data = (dataPlacares *)dados;
  HANDLE eventos[NUM_PLACAR];
  int indices[NUM_PLACAR];
  BYTE bufferLeitura[NUM_PLACAR][BUFFERSIZE]; // Um buffer para cada placar

  while (data->continuar) {
    DWORD countEventos = 0;

    WaitForSingleObject(data->hMutex, INFINITE);
    for (int i = 0; i < NUM_PLACAR; i++) {
      if (data->placares[i].hpipe != INVALID_HANDLE_VALUE) {

        // Se ainda não estiver a ler deste placar, inicia a leitura
        if (data->placares[i].ReadReady == NULL) {
          data->placares[i].ReadReady = CreateEvent(NULL, TRUE, FALSE, NULL);
          ZeroMemory(&data->placares[i].ovRead, sizeof(OVERLAPPED));
          data->placares[i].ovRead.hEvent = data->placares[i].ReadReady;

          DWORD bytesLidos;
          ReadFile(data->placares[i].hpipe, bufferLeitura[i], BUFFERSIZE,
                   &bytesLidos, &data->placares[i].ovRead);
        }

        // Guardamos o evento na lista para esperar por ele
        eventos[countEventos] = data->placares[i].ReadReady;
        indices[countEventos] = i;
        countEventos++;
      }
    }
    ReleaseMutex(data->hMutex);

    if (countEventos == 0) {
      Sleep(1000); // Se não há placares ligados, dorme 1 segundo
      continue;
    }

    // Fica à espera que algum dos placares envie uma mensagem (Timeout de 1s
    // para o ciclo não bloquear para sempre)
    DWORD resultado =
        WaitForMultipleObjects(countEventos, eventos, FALSE, 1000);

    if (resultado >= WAIT_OBJECT_0 &&
        resultado < WAIT_OBJECT_0 + countEventos) {
      int pos = resultado - WAIT_OBJECT_0;
      int idPlacar = indices[pos];

      DWORD bytesTransferidos;
      // GetOverlappedResult recolhe a mensagem que chegou
      if (GetOverlappedResult(data->placares[idPlacar].hpipe,
                              &data->placares[idPlacar].ovRead,
                              &bytesTransferidos, FALSE)) {

        BYTE tipoMsg =
            bufferLeitura[idPlacar][0]; // O 1º byte é sempre o 'tipo'

        if (tipoMsg == MSG_FIM_ALERTA) {
          _tprintf(_T("\n[Central] Placar %d informa: Alerta Terminado!\n> "),
                   data->placares[idPlacar].identificador);
          data->placares[idPlacar].alertaAtivo = FALSE;
          RemoverAlertaSHM(idPlacar);
        } else if (tipoMsg == MSG_DESLIGAR) {
          _tprintf(_T("\n[Central] Placar %d informa: Vou desligar!\n> "),
                   data->placares[idPlacar].identificador);

          RemoverAlertaSHM(idPlacar);

          // Enviar confirmação com sizeof(MSG_ALERTA) para corresponder ao
          // ReadFile da threadAlertas do Placar!
          MSG_ALERTA confDesligar;
          ZeroMemory(&confDesligar, sizeof(MSG_ALERTA));
          confDesligar.tipo = MSG_DESLIGAR;
          DWORD escritos;
          OVERLAPPED ovWrite;
          ZeroMemory(&ovWrite, sizeof(OVERLAPPED));
          ovWrite.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
          WriteFile(data->placares[idPlacar].hpipe, &confDesligar,
                    sizeof(MSG_ALERTA), &escritos, &ovWrite);
          GetOverlappedResult(data->placares[idPlacar].hpipe, &ovWrite,
                            &escritos, TRUE);
          CloseHandle(ovWrite.hEvent);

          CloseHandle(data->placares[idPlacar].hpipe);
          data->placares[idPlacar].hpipe = INVALID_HANDLE_VALUE;
        }

        // Limpar o evento para obrigar a fazer um novo ReadFile no próximo
        // ciclo
        CloseHandle(data->placares[idPlacar].ReadReady);
        data->placares[idPlacar].ReadReady = NULL;

      } else {
        // Erro: O Placar foi fechado abruptamente
        RemoverAlertaSHM(idPlacar);
        CloseHandle(data->placares[idPlacar].hpipe);
        data->placares[idPlacar].hpipe = INVALID_HANDLE_VALUE;
        CloseHandle(data->placares[idPlacar].ReadReady);
        data->placares[idPlacar].ReadReady = NULL;
      }
    }
  }
  return 0;
}

// Thread que decrementa a duração dos alertas em SHM a cada 1 segundo
DWORD WINAPI ThreadCountdownSHM(LPVOID dados) {
  dataPlacares *data = (dataPlacares *)dados;
  while (data->continuar) {
    Sleep(1000);
    BOOL alterado = FALSE;

    if (hMutexSync != NULL) {
      WaitForSingleObject(hMutexSync, INFINITE);
      if (pBufShm != NULL) {
        for (int i = 0; i < NUM_PLACAR; i++) {
          if (pBufShm->placar[i].identificador != 0 && pBufShm->placar[i].duracao > 0) {
            pBufShm->placar[i].duracao--;
            alterado = TRUE;
          }
        }
      }
      ReleaseMutex(hMutexSync);
    }

    if (alterado && hEventSync != NULL) {
      SetEvent(hEventSync);
      ResetEvent(hEventSync);
    }
  }
  return 0;
}

int _tmain(int argc, TCHAR *argv[]) {

#ifdef UNICODE
  _setmode(_fileno(stdin), _O_WTEXT);
  _setmode(_fileno(stdout), _O_WTEXT);
#endif

  // 1. Verificar se o utilizador passou o nome do pipe
  if (argc < 2) {
    _tprintf(
        _T("Erro: Falta o nome do pipe!\nUso: central.exe <nome_do_pipe> [nome_shm] [nome_sync]\n"));
    return -1;
  }

  TCHAR shmNome[TAM] = _T("ShmPlataforma");
  TCHAR syncNome[TAM] = _T("SyncPlataforma");

  if (argc >= 3) {
    _tcscpy_s(shmNome, TAM, argv[2]);
  }
  if (argc >= 4) {
    _tcscpy_s(syncNome, TAM, argv[3]);
  }

  // Criar Mutex de sincronização
  TCHAR mutexName[TAM + 20];
  _stprintf_s(mutexName, TAM + 20, _T("%sMutex"), syncNome);
  hMutexSync = CreateMutex(NULL, FALSE, mutexName);
  if (hMutexSync == NULL) {
    _tprintf(_T("[ERRO] Não foi possível criar o Mutex: %d\n"), GetLastError());
    return -1;
  }

  // Criar Evento de sincronização (Manual Reset, Inicialmente não sinalizado)
  TCHAR eventName[TAM + 20];
  _stprintf_s(eventName, TAM + 20, _T("%sEvent"), syncNome);
  hEventSync = CreateEvent(NULL, TRUE, FALSE, eventName);
  if (hEventSync == NULL) {
    _tprintf(_T("[ERRO] Não foi possível criar o Evento: %d\n"), GetLastError());
    CloseHandle(hMutexSync);
    return -1;
  }

  // Criar Memória Partilhada (File Mapping)
  hMapFile = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(SHM_ALERTA), shmNome);
  if (hMapFile == NULL) {
    _tprintf(_T("[ERRO] Não foi possível criar a Memória Partilhada: %d\n"), GetLastError());
    CloseHandle(hEventSync);
    CloseHandle(hMutexSync);
    return -1;
  }

  // Mapear a vista do ficheiro
  pBufShm = (SHM_ALERTA *)MapViewOfFile(hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SHM_ALERTA));
  if (pBufShm == NULL) {
    _tprintf(_T("[ERRO] Não foi possível mapear a Memória Partilhada: %d\n"), GetLastError());
    CloseHandle(hMapFile);
    CloseHandle(hEventSync);
    CloseHandle(hMutexSync);
    return -1;
  }

  // Inicializar a memória partilhada
  ZeroMemory(pBufShm, sizeof(SHM_ALERTA));

  // 2. Criar e inicializar caixa dos placares
  dataPlacares data;
  data.continuar = TRUE;
  data.hMutex = CreateMutex(NULL, FALSE, NULL);

  // 3. Formatar pipe
  _stprintf_s(data.pipeName, TAM, _T("\\\\.\\pipe\\%s"), argv[1]);

  // 4. Marcar todas as 20 vagas de placares como livres
  for (int i = 0; i < NUM_PLACAR; i++) {
    data.placares[i].hpipe = INVALID_HANDLE_VALUE;
    data.placares[i].alertaAtivo = FALSE;
    data.placares[i].ReadReady = NULL;
  }

  _tprintf(_T("A iniciar a Central no pipe: %s\n"), data.pipeName);
  _tprintf(_T("SHM criada: %s | Sincronização criada: %s\n"), shmNome, syncNome);

  // 5. Lançar a Thread do "Porteiro"
  HANDLE hThreadPipe = CreateThread(NULL, 0, ThreadPipe, &data, 0, NULL);

  // Lançar a Thread Leitora (Ouve todos os placares)
  HANDLE hThreadLer = CreateThread(NULL, 0, ThreadLerPlacares, &data, 0, NULL);

  // Lançar a Thread do Countdown da SHM
  HANDLE hThreadCountdown = CreateThread(NULL, 0, ThreadCountdownSHM, &data, 0, NULL);

  // 6. CMD
  TCHAR comando[50];
  do {
    _tprintf(_T("\nComandos: alerta, cancelar, listar, encerrar\n> "));
    _tscanf_s(_T("%s"), comando, 50);
    if (_tcscmp(comando, _T("listar")) == 0) {
      int cont = 0;
      WaitForSingleObject(data.hMutex, INFINITE);
      _tprintf(_T("\n--- PLACARES LIGADOS ---\n"));
      for (int i = 0; i < NUM_PLACAR; i++) {
        if (data.placares[i].hpipe != INVALID_HANDLE_VALUE) {
          _tprintf(_T(" Placar ID: %d | Alerta a decorrer: %s\n"),
                   data.placares[i].identificador,
                   data.placares[i].alertaAtivo ? _T("Sim") : _T("Nao"));
          cont++;
        }
      }
      if (cont == 0)
        _tprintf(_T(" Nenhum placar ligado de momento.\n"));
      _tprintf(_T("------------------------\n"));
      ReleaseMutex(data.hMutex);
    }
    else if (_tcscmp(comando, _T("cancelar")) == 0) {
        int idAlvo;

        // Lemos o ID que vem logo a seguir ao comando
        if (_tscanf_s(_T("%d"), &idAlvo) != 1) {
            _tprintf(_T("[ERRO] Formato inválido! Use: cancelar <id> (0 para todos)\n"));
        }
        else {
            WaitForSingleObject(data.hMutex, INFINITE);

            MSG_CMD msgCancel;
            msgCancel.tipo = MSG_CANCELAR_ALERTA;
            int cont = 0;

            for (int i = 0; i < NUM_PLACAR; i++) {
                // 1. Verificamos se o pipe é válido
                if (data.placares[i].hpipe != INVALID_HANDLE_VALUE) {

                    // 2. Filtramos pelo ID (0 para todos ou ID específico)
                    if (idAlvo == 0 || data.placares[i].identificador == idAlvo) {

                        // 3. Só enviamos o cancelamento se houver um alerta ativo para limpar
                        if (data.placares[i].alertaAtivo == TRUE) {
                            DWORD escritos;
                            OVERLAPPED ovWrite;
                            ZeroMemory(&ovWrite, sizeof(OVERLAPPED));

                            WriteFile(data.placares[i].hpipe, &msgCancel, sizeof(MSG_CMD), &escritos, &ovWrite);

                            data.placares[i].alertaAtivo = FALSE;
                            RemoverAlertaSHM(i);
                            cont++;
                        }
                    }
                }
            }

            if (cont == 0) {
                _tprintf(_T("[INFO] Nenhum alerta ativo encontrado para o ID %d.\n"), idAlvo);
            }
            else {
                _tprintf(_T("[INFO] Cancelamento enviado a %d placar(es)!\n"), cont);
            }

            ReleaseMutex(data.hMutex);
        }
    }
    else if (_tcscmp(comando, _T("alerta")) == 0) {
        MSG_ALERTA msgAlerta;
        int idAlvo;

        msgAlerta.tipo = MSG_NOVO_ALERTA;

        if (_tscanf_s(_T("%s %d %d"), msgAlerta.msg, (unsigned)_countof(msgAlerta.msg), &msgAlerta.duracao, &idAlvo) != 3) {
            _tprintf(_T("[ERRO] Formato inválido! Use: alerta <mensagem> <duração> <id>\n"));
            // Limpar o buffer caso o utilizador tenha digitado algo muito errado
            _fgetts(comando, 100, stdin);
        }
        else {

            WaitForSingleObject(data.hMutex, INFINITE);

            int enviados = 0;
            for (int i = 0; i < NUM_PLACAR; i++) {
                // Verificamos se o pipe é válido
                if (data.placares[i].hpipe != INVALID_HANDLE_VALUE) {

                    // Lógica do ID: Se idAlvo for 0 OU se o ID do placar coincidir com o pretendido
                    if (idAlvo == 0 || data.placares[i].identificador == idAlvo) {
                        DWORD escritos;
                        OVERLAPPED ovWrite;
                        ZeroMemory(&ovWrite, sizeof(OVERLAPPED));

                        // Enviamos a estrutura para o pipe do placar específico
                        WriteFile(data.placares[i].hpipe, &msgAlerta, sizeof(MSG_ALERTA), &escritos, &ovWrite);
                        data.placares[i].alertaAtivo = TRUE;
                        AdicionarAlertaSHM(i, data.placares[i].identificador, msgAlerta.duracao, msgAlerta.msg);
                        enviados++;
                    }
                }
            }

            if (enviados > 0)
                _tprintf(_T("[INFO] Alerta enviado para %d placar(es)!\n"), enviados);
            else
                _tprintf(_T("[AVISO] Nenhum placar encontrado com o ID %d.\n"), idAlvo);

            ReleaseMutex(data.hMutex);
        }
    }
  } while (_tcscmp(comando, _T("encerrar")) != 0);
  // 7. Se chegámos aqui é porque vamos fechar. Mandar todos encerrar.
  WaitForSingleObject(data.hMutex, INFINITE);
  MSG_CMD msgSair;
  msgSair.tipo = MSG_ENCERRAR;
  for (int i = 0; i < NUM_PLACAR; i++) {
    if (data.placares[i].hpipe != INVALID_HANDLE_VALUE) {
      DWORD escritos;
      OVERLAPPED ovWrite;
      ZeroMemory(&ovWrite, sizeof(OVERLAPPED));
      WriteFile(data.placares[i].hpipe, &msgSair, sizeof(MSG_CMD), &escritos,
                &ovWrite);
    }
  }
  ReleaseMutex(data.hMutex);

  // Sinalizar encerramento aos Monitores
  if (hMutexSync != NULL) {
    WaitForSingleObject(hMutexSync, INFINITE);
    if (pBufShm != NULL) {
      pBufShm->desligar = TRUE;
    }
    ReleaseMutex(hMutexSync);
  }
  if (hEventSync != NULL) {
    SetEvent(hEventSync);
    ResetEvent(hEventSync);
  }

  // Esperar um pouco para os monitores lerem o desligar
  Sleep(500);

  // Parar a thread de countdown
  data.continuar = FALSE;
  if (hThreadCountdown != NULL) {
    WaitForSingleObject(hThreadCountdown, 2000);
    CloseHandle(hThreadCountdown);
  }

  // Cleanup SHM & Sync
  if (pBufShm != NULL) {
    UnmapViewOfFile(pBufShm);
  }
  if (hMapFile != NULL) {
    CloseHandle(hMapFile);
  }
  if (hEventSync != NULL) {
    CloseHandle(hEventSync);
  }
  if (hMutexSync != NULL) {
    CloseHandle(hMutexSync);
  }

  return 0;
}