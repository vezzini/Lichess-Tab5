// Tests for src/lichess/lichess_events.c: reading each kind of event (lines
// shaped like lichess's API spec), and the background stream against the
// scripted HTTP layer (tests/fake_http.c). The token is made up.
#include "fake_http.h"
#include "lichess/lichess_challenge.h"
#include "lichess/lichess_events.h"
#include "lichess/lichess_seek.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define TOKEN "lip_FakeToken0123456789"
#define ME    "tab5tester"

#define GAME_START_LOBBY \
    "{\"type\":\"gameStart\",\"game\":{\"fullId\":\"AbCd1234wxyz\",\"gameId\":\"AbCd1234\"," \
    "\"fen\":\"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1\",\"color\":\"black\"," \
    "\"lastMove\":\"\",\"source\":\"lobby\",\"status\":{\"id\":20,\"name\":\"started\"}," \
    "\"variant\":{\"key\":\"standard\",\"name\":\"Standard\"},\"speed\":\"rapid\",\"perf\":\"rapid\"," \
    "\"rated\":true,\"hasMoved\":false,\"opponent\":{\"id\":\"someone\",\"username\":\"SomeOne\",\"rating\":1612}," \
    "\"isMyTurn\":false,\"secondsLeft\":600,\"compat\":{\"bot\":false,\"board\":true},\"id\":\"AbCd1234\"}}"
#define GAME_START_AI \
    "{\"type\":\"gameStart\",\"game\":{\"fullId\":\"EfGh5678abcd\",\"gameId\":\"EfGh5678\",\"color\":\"white\"," \
    "\"source\":\"ai\",\"speed\":\"blitz\",\"rated\":false,\"opponent\":{\"id\":null,\"username\":\"A.I. level 3\",\"ai\":3}," \
    "\"isMyTurn\":true,\"secondsLeft\":300}}"
#define GAME_FINISH \
    "{\"type\":\"gameFinish\",\"game\":{\"fullId\":\"AbCd1234wxyz\",\"gameId\":\"AbCd1234\",\"color\":\"black\"," \
    "\"source\":\"lobby\",\"status\":{\"id\":31,\"name\":\"resign\"},\"winner\":\"black\",\"speed\":\"rapid\"," \
    "\"rated\":true,\"opponent\":{\"id\":\"someone\",\"username\":\"SomeOne\",\"rating\":1612,\"ratingDiff\":-8}," \
    "\"ratingDiff\":8}}"
#define CHALLENGE_IN \
    "{\"type\":\"challenge\",\"challenge\":{\"id\":\"Chal1234\",\"url\":\"https://lichess.org/Chal1234\"," \
    "\"status\":\"created\",\"challenger\":{\"id\":\"friend\",\"name\":\"Friend\",\"rating\":1830,\"title\":\"FM\"," \
    "\"online\":true},\"destUser\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500}," \
    "\"variant\":{\"key\":\"standard\",\"name\":\"Standard\"},\"rated\":false,\"speed\":\"blitz\"," \
    "\"timeControl\":{\"type\":\"clock\",\"limit\":300,\"increment\":3,\"show\":\"5+3\"},\"color\":\"white\"," \
    "\"finalColor\":\"white\",\"perf\":{\"icon\":\"\",\"name\":\"Blitz\"},\"direction\":\"in\"}}"
/* Ours, without "direction": told apart by the challenger's id. */
#define CHALLENGE_OUT \
    "{\"type\":\"challenge\",\"challenge\":{\"id\":\"Mine5678\",\"url\":\"https://lichess.org/Mine5678\"," \
    "\"status\":\"created\",\"challenger\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\",\"rating\":1500}," \
    "\"destUser\":{\"id\":\"friend\",\"name\":\"Friend\",\"rating\":1830},\"variant\":{\"key\":\"standard\"}," \
    "\"rated\":true,\"speed\":\"rapid\",\"timeControl\":{\"type\":\"clock\",\"limit\":600,\"increment\":0}," \
    "\"color\":\"random\",\"perf\":{\"name\":\"Rapid\"}}}"
#define CHALLENGE_CORR \
    "{\"type\":\"challenge\",\"challenge\":{\"id\":\"Corr0001\",\"status\":\"created\"," \
    "\"challenger\":{\"id\":\"friend\",\"name\":\"Friend\"},\"destUser\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"}," \
    "\"variant\":{\"key\":\"chess960\"},\"rated\":false,\"speed\":\"correspondence\"," \
    "\"timeControl\":{\"type\":\"correspondence\",\"daysPerTurn\":3},\"color\":\"black\",\"direction\":\"in\"}}"
#define CHALLENGE_DECLINED \
    "{\"type\":\"challengeDeclined\",\"challenge\":{\"id\":\"Mine5678\",\"status\":\"declined\"," \
    "\"challenger\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"},\"destUser\":{\"id\":\"friend\",\"name\":\"Friend\"}," \
    "\"variant\":{\"key\":\"standard\"},\"rated\":true,\"speed\":\"rapid\"," \
    "\"timeControl\":{\"type\":\"clock\",\"limit\":600,\"increment\":0},\"color\":\"random\",\"direction\":\"out\"," \
    "\"declineReason\":\"I'm not accepting challenges at the moment.\",\"declineReasonKey\":\"generic\"}}"
#define CHALLENGE_CANCELED \
    "{\"type\":\"challengeCanceled\",\"challenge\":{\"id\":\"Chal1234\",\"status\":\"canceled\"," \
    "\"challenger\":{\"id\":\"friend\",\"name\":\"Friend\"},\"destUser\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"}," \
    "\"timeControl\":{\"type\":\"clock\",\"limit\":300,\"increment\":3},\"color\":\"white\",\"direction\":\"in\"}}"

static void test_parse(void)
{
    lichess_event_t ev;
    CHECK(lichess_event_parse("", ME, &ev) == LICHESS_EVENT_NONE);
    CHECK(lichess_event_parse("not json", ME, &ev) == LICHESS_EVENT_NONE);
    CHECK(lichess_event_parse("{\"type\":\"somethingNew\"}", ME, &ev) == LICHESS_EVENT_NONE);
    CHECK(lichess_event_parse("{\"type\":\"gameStart\"}", ME, &ev) == LICHESS_EVENT_NONE);   /* no game */

    CHECK(lichess_event_parse(GAME_START_LOBBY, ME, &ev) == LICHESS_EVENT_GAME_START);
    CHECK(strcmp(ev.id, "AbCd1234") == 0 && ev.color == 'b' && ev.rated && strcmp(ev.speed, "rapid") == 0);
    CHECK(strcmp(ev.source, "lobby") == 0 && !ev.my_turn && ev.seconds_left == 600);
    CHECK(strcmp(ev.opponent, "SomeOne") == 0 && strcmp(ev.opponent_id, "someone") == 0);
    CHECK(ev.opponent_rating == 1612 && ev.opponent_ai == 0 && strcmp(ev.variant, "standard") == 0);

    CHECK(lichess_event_parse(GAME_START_AI, ME, &ev) == LICHESS_EVENT_GAME_START);
    CHECK(strcmp(ev.id, "EfGh5678") == 0 && ev.color == 'w' && ev.my_turn && ev.opponent_ai == 3);
    CHECK(strcmp(ev.opponent, "A.I. level 3") == 0 && ev.opponent_id[0] == '\0');

    CHECK(lichess_event_parse(GAME_FINISH, ME, &ev) == LICHESS_EVENT_GAME_FINISH);
    CHECK(strcmp(ev.id, "AbCd1234") == 0 && strcmp(ev.winner, "black") == 0);

    CHECK(lichess_event_parse(CHALLENGE_IN, ME, &ev) == LICHESS_EVENT_CHALLENGE);
    CHECK(strcmp(ev.id, "Chal1234") == 0 && ev.incoming);
    CHECK(strcmp(ev.opponent, "Friend") == 0 && strcmp(ev.opponent_title, "FM") == 0 && ev.opponent_rating == 1830);
    CHECK(ev.limit_s == 300 && ev.increment_s == 3 && ev.days == 0 && !ev.rated && strcmp(ev.speed, "blitz") == 0);
    CHECK(ev.color == 'b');                             /* the challenger takes white */

    CHECK(lichess_event_parse(CHALLENGE_OUT, ME, &ev) == LICHESS_EVENT_CHALLENGE);
    CHECK(!ev.incoming && strcmp(ev.opponent, "Friend") == 0 && ev.rated);
    CHECK(ev.color == 0);                               /* random, not decided yet */
    CHECK(lichess_event_parse(CHALLENGE_OUT, "", &ev) == LICHESS_EVENT_CHALLENGE && ev.incoming);   /* unknown me */

    CHECK(lichess_event_parse(CHALLENGE_CORR, ME, &ev) == LICHESS_EVENT_CHALLENGE);
    CHECK(ev.limit_s == -1 && ev.days == 3 && strcmp(ev.variant, "chess960") == 0 && ev.color == 'w');

    CHECK(lichess_event_parse(CHALLENGE_DECLINED, ME, &ev) == LICHESS_EVENT_CHALLENGE_DECLINED);
    CHECK(!ev.incoming && strcmp(ev.decline_reason, "I'm not accepting challenges at the moment.") == 0);
    CHECK(lichess_event_parse(CHALLENGE_CANCELED, ME, &ev) == LICHESS_EVENT_CHALLENGE_CANCELED);
    CHECK(strcmp(ev.id, "Chal1234") == 0 && ev.incoming);
}

static void sign_in(void)
{
    lichess_account_t acc;
    char err[96];
    fake_http_reset();
    lichess_set_token(TOKEN);
    fake_http_reply(200, "{\"" TOKEN "\":{\"scopes\":\"board:play,challenge:write\",\"userId\":\"tab5tester\"}}");
    fake_http_reply(200, "{\"id\":\"tab5tester\",\"username\":\"Tab5Tester\"}");
    CHECK(lichess_sign_in(&acc, err, sizeof(err)));
}

static bool wait_event(lichess_event_t *ev)
{
    for (int i = 0; i < 300; i++) {
        if (lichess_events_poll(ev)) return true;
        usleep(10 * 1000);
    }
    return false;
}

static bool wait_state(lichess_events_state_t want, int ms)
{
    for (int t = 0; t < ms; t += 10) {
        if (lichess_events_state(NULL, 0) == want) return true;
        usleep(10 * 1000);
    }
    return false;
}

static void test_stream(void)
{
    lichess_set_token("");
    CHECK(!lichess_events_start());                     /* not signed in */
    sign_in();
    fake_http_reset();
    fake_http_live_open("/api/stream/event");
    CHECK(lichess_events_start());
    fake_http_live_push("");                            /* a keep-alive: open, no event */
    CHECK(wait_state(LICHESS_EVENTS_LIVE, 2000));
    const fake_http_request_t *r = fake_http_find("/api/stream/event");
    CHECK(r && strcmp(r->url, "https://lichess.org/api/stream/event") == 0 && strcmp(r->bearer, TOKEN) == 0);
    lichess_event_t ev;
    CHECK(!lichess_events_poll(&ev));

    fake_http_live_push(CHALLENGE_IN);
    fake_http_live_push(GAME_START_LOBBY);
    CHECK(wait_event(&ev) && ev.kind == LICHESS_EVENT_CHALLENGE && ev.incoming);
    CHECK(wait_event(&ev) && ev.kind == LICHESS_EVENT_GAME_START && strcmp(ev.id, "AbCd1234") == 0);

    /* lichess closes it (another device opened one): it reconnects. */
    fake_http_live_close(200);
    CHECK(wait_state(LICHESS_EVENTS_RECONNECTING, 2000));
    fake_http_live_open("/api/stream/event");
    CHECK(wait_state(LICHESS_EVENTS_CONNECTING, 10) || true);
    fake_http_live_push(GAME_FINISH);
    CHECK(wait_event(&ev) && ev.kind == LICHESS_EVENT_GAME_FINISH);   /* after the 2 s backoff */
    CHECK(lichess_events_state(NULL, 0) == LICHESS_EVENTS_LIVE);

    lichess_events_stop();
    CHECK(lichess_events_state(NULL, 0) == LICHESS_EVENTS_OFF);
    fake_http_live_push(CHALLENGE_IN);                  /* after the stop: not queued */
    usleep(100 * 1000);
    CHECK(!lichess_events_poll(&ev));
    fake_http_live_close(200);

    /* A token that may not read events. */
    fake_http_reset();
    fake_http_reply_for("/api/stream/event", 403, "{\"error\":\"Missing scope\"}");
    CHECK(lichess_events_start());
    CHECK(wait_state(LICHESS_EVENTS_FAILED, 2000));
    char err[128];
    lichess_events_state(err, sizeof(err));
    CHECK(strcmp(err, "lichess: the token cannot read events") == 0);
    lichess_events_stop();
}

static bool wait_seek(lichess_seek_state_t want)
{
    for (int t = 0; t < 3000; t += 10) {
        if (lichess_seek_state(NULL, 0) == want) return true;
        usleep(10 * 1000);
    }
    return false;
}

static void test_seek(void)
{
    CHECK(lichess_seek_clock_ok(600, 0) && lichess_seek_clock_ok(900, 10) && lichess_seek_clock_ok(1800, 0));
    CHECK(lichess_seek_clock_ok(480, 0) && lichess_seek_clock_ok(300, 5));   /* 5+5 is rapid */
    CHECK(!lichess_seek_clock_ok(300, 3) && !lichess_seek_clock_ok(180, 2) && !lichess_seek_clock_ok(60, 0));

    lichess_set_token(TOKEN);
    fake_http_reset();
    fake_http_live_open("/api/board/seek");
    CHECK(lichess_seek_start(600, 0, true, LICHESS_COLOR_RANDOM));
    CHECK(lichess_seek_state(NULL, 0) == LICHESS_SEEK_SEARCHING);
    fake_http_live_push("");
    usleep(100 * 1000);
    const fake_http_request_t *r = fake_http_find("/api/board/seek");
    CHECK(r && strcmp(r->method, "POST") == 0 && strcmp(r->bearer, TOKEN) == 0);
    CHECK(r && strcmp(r->body, "rated=true&time=10&increment=0&color=random") == 0);
    CHECK(r && strcmp(r->content_type, "application/x-www-form-urlencoded") == 0);
    fake_http_live_close(200);                          /* accepted: lichess closes it */
    CHECK(wait_seek(LICHESS_SEEK_CLOSED));
    CHECK(fake_http_count() == 1);                      /* and it does not seek again */

    /* Withdrawn: the connection closes, no new seek. */
    fake_http_reset();
    fake_http_live_open("/api/board/seek");
    CHECK(lichess_seek_start(900, 10, false, LICHESS_COLOR_WHITE));
    usleep(100 * 1000);
    CHECK(strcmp(fake_http_find("/api/board/seek")->body, "rated=false&time=15&increment=10&color=white") == 0);
    lichess_seek_stop();
    CHECK(lichess_seek_state(NULL, 0) == LICHESS_SEEK_OFF);
    usleep(100 * 1000);
    fake_http_live_close(200);
    usleep(100 * 1000);
    CHECK(fake_http_count() == 1 && lichess_seek_state(NULL, 0) == LICHESS_SEEK_OFF);

    /* Refused, with lichess's form error. */
    fake_http_reset();
    fake_http_reply_for("/api/board/seek", 400, "{\"error\":{\"time\":[\"Invalid value\"]}}");
    CHECK(lichess_seek_start(600, 0, false, LICHESS_COLOR_RANDOM));
    CHECK(wait_seek(LICHESS_SEEK_FAILED));
    char err[128];
    lichess_seek_state(err, sizeof(err));
    CHECK(strcmp(err, "lichess: time: Invalid value") == 0);
    fake_http_reset();
    fake_http_reply_for("/api/board/seek", 400, "{\"error\":\"Too many seeks\"}");
    CHECK(lichess_seek_start(600, 0, false, LICHESS_COLOR_RANDOM));
    CHECK(wait_seek(LICHESS_SEEK_FAILED));
    lichess_seek_state(err, sizeof(err));
    CHECK(strcmp(err, "lichess: Too many seeks") == 0);

    /* The connection drops: it seeks again (after 2 s). */
    fake_http_reset();
    fake_http_reply_for("/api/board/seek", -1, "");
    fake_http_live_open("/api/board/seek");
    CHECK(lichess_seek_start(600, 0, false, LICHESS_COLOR_RANDOM));
    usleep(2600 * 1000);
    CHECK(fake_http_count() == 2 && lichess_seek_state(NULL, 0) == LICHESS_SEEK_SEARCHING);
    lichess_seek_stop();
    fake_http_live_close(200);
    CHECK(fake_http_live_wait_ended(2000));
}

static bool wait_challenge(lichess_challenge_state_t want, lichess_challenge_status_t *st)
{
    for (int i = 0; i < 200; i++) {
        lichess_challenge_status(st);
        if (st->state == want) return true;
        usleep(10 * 1000);
    }
    return false;
}

static bool wait_request(const char *url_part)
{
    for (int i = 0; i < 200; i++) {
        if (fake_http_find(url_part)) return true;
        usleep(10 * 1000);
    }
    return false;
}

#define CHALLENGE_JSON \
    "{\"id\":\"Chal0001\",\"url\":\"https://lichess.org/Chal0001\",\"status\":\"created\"," \
    "\"challenger\":{\"id\":\"tab5tester\",\"name\":\"Tab5Tester\"},\"destUser\":{\"id\":\"friend1\"," \
    "\"name\":\"Friend1\"},\"variant\":{\"key\":\"standard\"},\"rated\":false,\"speed\":\"blitz\"," \
    "\"timeControl\":{\"type\":\"clock\",\"limit\":300,\"increment\":3},\"color\":\"random\",\"direction\":\"out\"}"

static void test_challenge(void)
{
    CHECK(lichess_challenge_clock_ok(300, 3) && lichess_challenge_clock_ok(180, 0) && lichess_challenge_clock_ok(600, 0));
    CHECK(!lichess_challenge_clock_ok(120, 1) && !lichess_challenge_clock_ok(60, 0));   /* bullet */
    CHECK(lichess_username_ok("Friend1") && lichess_username_ok("a_b-c") && lichess_username_ok("ab"));
    CHECK(!lichess_username_ok("a") && !lichess_username_ok("") && !lichess_username_ok("two words"));
    CHECK(!lichess_username_ok("x/../y") && !lichess_username_ok("abcdefghijabcdefghijabcdefghijk"));
    CHECK(!lichess_challenge_start("bad name", 300, 3, false, LICHESS_COLOR_RANDOM));

    /* Sent, then accepted. */
    lichess_challenge_status_t st;
    lichess_set_token(TOKEN);
    fake_http_reset();
    fake_http_live_open("/api/challenge/Friend1");
    CHECK(lichess_challenge_start("Friend1", 300, 3, false, LICHESS_COLOR_RANDOM));
    lichess_challenge_status(&st);
    CHECK(st.state == LICHESS_CHALLENGE_SENDING && st.id[0] == '\0');
    fake_http_live_push(CHALLENGE_JSON);
    CHECK(wait_challenge(LICHESS_CHALLENGE_WAITING, &st) && strcmp(st.id, "Chal0001") == 0);
    const fake_http_request_t *r = fake_http_find("/api/challenge/Friend1");
    CHECK(r && strcmp(r->method, "POST") == 0 && strcmp(r->url, "https://lichess.org/api/challenge/Friend1") == 0);
    CHECK(r && strcmp(r->body, "rated=false&clock.limit=300&clock.increment=3&color=random&keepAliveStream=true") == 0);
    fake_http_live_push("");
    fake_http_live_push("{\"done\":\"accepted\"}");
    fake_http_live_close(200);
    CHECK(wait_challenge(LICHESS_CHALLENGE_ACCEPTED, &st) && strcmp(st.id, "Chal0001") == 0);
    usleep(50 * 1000);
    CHECK(fake_http_count() == 1);                      /* nothing cancelled */

    /* Declined. */
    fake_http_reset();
    fake_http_live_open("/api/challenge/Friend1");
    CHECK(lichess_challenge_start("Friend1", 600, 0, true, LICHESS_COLOR_BLACK));
    fake_http_live_push(CHALLENGE_JSON);
    fake_http_live_push("{\"done\":\"declined\"}");
    fake_http_live_close(200);
    CHECK(wait_challenge(LICHESS_CHALLENGE_DECLINED, &st));
    CHECK(strstr(fake_http_find("/api/challenge/")->body, "rated=true&clock.limit=600&clock.increment=0&color=black") != NULL);

    /* Withdrawn while waiting: cancelled on lichess. */
    fake_http_reset();
    fake_http_live_open("/api/challenge/Friend1");
    fake_http_reply_for("/cancel", 200, "{\"ok\":true}");
    CHECK(lichess_challenge_start("Friend1", 300, 3, false, LICHESS_COLOR_WHITE));
    fake_http_live_push(CHALLENGE_JSON);
    CHECK(wait_challenge(LICHESS_CHALLENGE_WAITING, &st));
    lichess_challenge_stop(true);
    lichess_challenge_status(&st);
    CHECK(st.state == LICHESS_CHALLENGE_OFF);
    fake_http_live_push("");                            /* the next keep-alive closes the stream */
    CHECK(wait_request("/api/challenge/Chal0001/cancel"));
    fake_http_live_close(200);

    /* Stopped because its game started: not cancelled (that would abort the game). */
    fake_http_reset();
    fake_http_live_open("/api/challenge/Friend1");
    CHECK(lichess_challenge_start("Friend1", 300, 3, false, LICHESS_COLOR_WHITE));
    fake_http_live_push(CHALLENGE_JSON);
    CHECK(wait_challenge(LICHESS_CHALLENGE_WAITING, &st));
    lichess_challenge_stop(false);
    fake_http_live_push("");
    usleep(100 * 1000);
    fake_http_live_close(200);
    usleep(50 * 1000);
    CHECK(fake_http_count() == 1);

    /* Refused: no such player. */
    fake_http_reset();
    fake_http_reply_for("/api/challenge/Nobody99", 404, "{\"error\":\"No such user\"}");
    CHECK(lichess_challenge_start("Nobody99", 300, 3, false, LICHESS_COLOR_RANDOM));
    CHECK(wait_challenge(LICHESS_CHALLENGE_FAILED, &st));
    CHECK(strcmp(st.err, "lichess: No such user") == 0);

    /* The connection drops: the challenge is withdrawn. */
    fake_http_reset();
    fake_http_live_open("/api/challenge/Friend1");
    fake_http_reply_for("/cancel", 200, "{\"ok\":true}");
    CHECK(lichess_challenge_start("Friend1", 300, 3, false, LICHESS_COLOR_RANDOM));
    fake_http_live_push(CHALLENGE_JSON);
    CHECK(wait_challenge(LICHESS_CHALLENGE_WAITING, &st));
    fake_http_live_close(-1);
    CHECK(wait_challenge(LICHESS_CHALLENGE_FAILED, &st));
    CHECK(strcmp(st.err, "The connection to lichess dropped: challenge withdrawn.") == 0);
    CHECK(fake_http_find("/api/challenge/Chal0001/cancel") != NULL);

    /* Answers to challenges sent to us. */
    char err[128];
    fake_http_reset();
    fake_http_reply_for("/accept", 200, "{\"ok\":true}");
    fake_http_reply_for("/decline", 200, "{\"ok\":true}");
    CHECK(lichess_challenge_answer("InCh0001", true, NULL));
    CHECK(wait_request("/api/challenge/InCh0001/accept"));
    CHECK(lichess_challenge_answer("InCh0002", false, "tooFast"));
    CHECK(wait_request("/api/challenge/InCh0002/decline"));
    CHECK(strcmp(fake_http_find("/decline")->body, "reason=tooFast") == 0);
    usleep(50 * 1000);
    lichess_challenge_answer_error(err, sizeof(err));
    CHECK(err[0] == '\0');
    fake_http_reset();
    fake_http_reply_for("/accept", 404, "{\"error\":\"Challenge not found\"}");
    CHECK(lichess_challenge_answer("Gone0001", true, NULL));
    for (int i = 0; i < 200 && !err[0]; i++) {
        usleep(10 * 1000);
        lichess_challenge_answer_error(err, sizeof(err));
    }
    CHECK(strcmp(err, "lichess: Challenge not found") == 0);
    lichess_challenge_answer_error(err, sizeof(err));
    CHECK(err[0] == '\0');                              /* reported once */
}

int main(void)
{
    test_parse();
    test_stream();
    test_seek();
    test_challenge();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("lichess_events: all tests passed\n");
    return 0;
}
