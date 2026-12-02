/*
 * Minimal TDLib client for smoke tests against Cat Messenger (CatGram).
 *
 * Drives the patched libtdjson through the login flow and prints the server
 * response for every authorisation step, so a broken DC/RSA/api_id shows up
 * immediately instead of as a silent hang.
 *
 *   ./tdjson-probe <libtdjson path> <phone> [api_id] [api_hash]
 *
 * The phone number is required on purpose: without it TDLib still sends an
 * auth.sendCode request, and there is no reason to poke the production server
 * from an unattended script.
 *
 * Exit codes: 0 = reached ready, 2 = login progress stopped early,
 *             3 = TDLib reported an error, 4 = timed out.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef _WIN32
#include <windows.h>
typedef HMODULE lib_t;
#define LOAD(lib) LoadLibraryA(lib)
#define SYM(lib, name) ((void *)GetProcAddress(lib, name))
#else
#include <dlfcn.h>
typedef void *lib_t;
#define LOAD(lib) dlopen(lib, RTLD_NOW | RTLD_LOCAL)
#define SYM(lib, name) dlsym(lib, name)
#endif

/* Two APIs live in libtdjson and their handle types differ: the global
 * td_create_client_id/td_send family passes an int client id, the
 * td_json_client_* family passes an opaque void*. td_destroy does not exist. */
typedef struct {
  int is_handle_api;
  void *handle;
  int client_id;
} client_t;

typedef int (*create_id_fn)(void);
typedef void (*send_id_fn)(int, const char *);
typedef const char *(*receive_global_fn)(double);
typedef void *(*create_handle_fn)(void);
typedef void (*send_handle_fn)(void *, const char *);
typedef const char *(*receive_handle_fn)(void *, double);
typedef void (*destroy_handle_fn)(void *);

static void jget(const char *json, const char *key, char *out, size_t cap) {
  char needle[64];
  snprintf(needle, sizeof needle, "\"%s\":", key);
  const char *p = strstr(json, needle);
  out[0] = '\0';
  if (!p)
    return;
  p += strlen(needle);
  while (*p == ' ')
    p++;
  size_t n = 0;
  if (*p == '"') {
    p++;
    while (*p && *p != '"' && n + 1 < cap)
      out[n++] = *p++;
  } else {
    while (*p && *p != ',' && *p != '}' && n + 1 < cap)
      out[n++] = *p++;
  }
  out[n] = '\0';
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <libtdjson> <phone> [api_id] [api_hash]\n", argv[0]);
    return 1;
  }
  const char *phone = argv[2];
  const char *api_id = argc > 3 ? argv[3] : "2040";
  const char *api_hash = argc > 4 ? argv[4] : "b18441a1ff607e10a989891a5462e627";
  const char *code_arg = argc > 5 ? argv[5] : getenv("E2E_CODE");
  const char *pass_arg = argc > 6 ? argv[6] : getenv("E2E_PASSWORD");
  if (code_arg && !*code_arg)
    code_arg = NULL; /* an empty env var means "not provided" */

  lib_t lib = LOAD(argv[1]);
  if (!lib) {
#ifdef _WIN32
    fprintf(stderr, "cannot load %s (error %lu)\n", argv[1], GetLastError());
#else
    fprintf(stderr, "cannot load %s: %s\n", argv[1], dlerror());
#endif
    return 1;
  }

  create_id_fn create_id = (create_id_fn)SYM(lib, "td_create_client_id");
  send_id_fn send_id = (send_id_fn)SYM(lib, "td_send");
  receive_global_fn receive_global = (receive_global_fn)SYM(lib, "td_receive");
  create_handle_fn create_handle = (create_handle_fn)SYM(lib, "td_json_client_create");
  send_handle_fn send_handle = (send_handle_fn)SYM(lib, "td_json_client_send");
  receive_handle_fn receive_handle = (receive_handle_fn)SYM(lib, "td_json_client_receive");
  destroy_handle_fn destroy_handle = (destroy_handle_fn)SYM(lib, "td_json_client_destroy");

  client_t client = {0};

#define SEND(json)                                                  \
  do {                                                              \
    if (client.is_handle_api)                                       \
      send_handle(client.handle, (json));                           \
    else                                                            \
      send_id(client.client_id, (json));                            \
  } while (0)

  client.is_handle_api =
      create_id == NULL || send_id == NULL || receive_global == NULL;
  if (client.is_handle_api) {
    if (!create_handle || !send_handle || !receive_handle || !destroy_handle) {
      fprintf(stderr, "%s exports neither tdjson API\n", argv[1]);
      return 1;
    }
    client.handle = create_handle();
    printf("api: td_json_client_* (handle)\n");
  } else {
    client.client_id = create_id();
    printf("api: td_create_client_id (int)\n");
  }

  char buf[2048];
  snprintf(buf, sizeof buf,
           "{\"@type\":\"setLogVerbosityLevel\",\"new_verbosity_level\":%s}",
           getenv("E2E_TDLOG") ? getenv("E2E_TDLOG") : "0");
  SEND(buf);

  snprintf(buf, sizeof buf, "{\"@type\":\"getOption\",\"name\":\"version\"}");
  SEND(buf);

  time_t deadline = time(NULL) + 120;
  int saw_ready = 0, consecutive_errors = 0, last_error = 0;

  while (time(NULL) < deadline) {
    const char *event = client.is_handle_api ? receive_handle(client.handle, 1.0)
                                        : receive_global(1.0);
    if (!event)
      continue;

    char type[128], state[128], code[64], message[512];
    jget(event, "@type", type, sizeof type);

    if (strcmp(type, "updateOption") == 0) {
      char name[64], value[256];
      jget(event, "name", name, sizeof name);
      if (strcmp(name, "version") == 0) {
        /* value is an optionValueString object; dig out its inner "value" */
        const char *inner = strstr(event, "\"@type\":\"optionValueString\"");
        jget(inner ? inner : event, "value", value, sizeof value);
        printf("tdlib version: %s\n", value[0] ? value : "?");
        printf("api_id: %s\n", api_id);
        fflush(stdout);
      }
    } else if (strcmp(type, "updateAuthorizationState") == 0) {
      jget(event, "authorization_state", state, sizeof state);
      /* the nested object's @type lands in `state` on the first match */
      char nested[128] = {0};
      jget(event + (strstr(event, "\"authorization_state\"") - event),
           "@type", nested, sizeof nested);
      printf("auth state: %s\n", nested[0] ? nested : state);
      fflush(stdout);

      if (strstr(event, "authorizationStateReady")) {
        printf("\n==> READY: login succeeded against the self-hosted DC\n");
        saw_ready = 1;
        break;
      }
      if (strstr(event, "authorizationStateClosed")) {
        fprintf(stderr, "client closed before reaching ready\n");
        if (client.is_handle_api)
          destroy_handle(client.handle);
        return 2;
      }
      if (strstr(event, "authorizationStateWaitTdlibParameters")) {
        snprintf(buf, sizeof buf,
                 "{\"@type\":\"setTdlibParameters\",\"database_directory\":\"/tmp/tdjson-probe-db\","
                 "\"use_message_database\":false,\"use_secret_chats\":false,"
                 "\"api_id\":%s,\"api_hash\":\"%s\",\"system_language_code\":\"en\","
                 "\"device_model\":\"e2e\",\"system_version\":\"1\",\"application_version\":\"1\"}",
                 api_id, api_hash);
        SEND(buf);
      } else if (strstr(event, "authorizationStateWaitPhoneNumber")) {
        /* must come after setTdlibParameters, else TDLib rejects it */
        snprintf(buf, sizeof buf,
                 "{\"@type\":\"setAuthenticationPhoneNumber\",\"phone_number\":\"%s\","
                 "\"settings\":{\"@type\":\"phoneNumberAuthenticationSettings\","
                 "\"allow_flash_call\":false,\"is_current_phone_number\":false,"
                 "\"allow_sms_retriever_api\":false}}",
                 phone);
        SEND(buf);
      } else if (strstr(event, "authorizationStateWaitCode")) {
        /* The code is bound to the phone_code_hash of THIS auth.sendCode, so a
         * code supplied before the run cannot be used. Read it from the tty
         * when one is available. */
        const char *code = code_arg;
        char typed[64];
        if (!code) {
          printf("==> code required\n");
          fflush(stdout);
          printf("    enter the code: ");
          fflush(stdout);
          if (!fgets(typed, sizeof typed, stdin)) {
            if (client.is_handle_api)
              destroy_handle(client.handle);
            return 2;
          }
          typed[strcspn(typed, "\r\n")] = '\0';
          code = typed;
        }
        printf("    submitting code %s\n", code);
        snprintf(buf, sizeof buf, "{\"@type\":\"checkAuthenticationCode\",\"code\":\"%s\"}",
                 code);
        SEND(buf);
        code_arg = NULL; /* only submit once */
      } else if (strstr(event, "authorizationStateWaitPassword")) {
        const char *pass = pass_arg;
        char ptyped[256];
        if (!pass) {
          printf("==> 2FA password required\n    enter the password: ");
          fflush(stdout);
          if (!fgets(ptyped, sizeof ptyped, stdin)) {
            if (client.is_handle_api)
              destroy_handle(client.handle);
            return 2;
          }
          ptyped[strcspn(ptyped, "\r\n")] = '\0';
          pass = ptyped;
        }
        snprintf(buf, sizeof buf,
                 "{\"@type\":\"checkAuthenticationPassword\",\"password\":\"%s\"}", pass);
        SEND(buf);
        pass_arg = NULL;
        printf("    password submitted\n");
      } else if (strstr(event, "authorizationStateWaitRegistration")) {
        printf("==> phone is not registered on this DC\n");
        if (client.is_handle_api)
          destroy_handle(client.handle);
        return 2;
      }
    } else if (strcmp(type, "error") == 0) {
      jget(event, "code", code, sizeof code);
      jget(event, "message", message, sizeof message);
      fprintf(stderr, "tdlib error %s: %s\n", code, message);
      last_error = atoi(code);
      if (++consecutive_errors >= 3)
        break;
    } else if (strncmp(type, "update", 6) != 0) {
      /* non-update responses are login progress worth seeing */
      printf("response: %s\n", event);
      fflush(stdout);
    }
  }

  if (client.is_handle_api)
    destroy_handle(client.handle);
  if (saw_ready)
    return 0;
  if (last_error)
    return 3;
  fprintf(stderr, "timed out waiting for authorizationStateReady\n");
  return 4;
}
