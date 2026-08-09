/*
 * ramview_gui.cpp - Monitor remoto de memoria RAMView (Desktop UI).
 *
 * GUI de Dear ImGui (backend SDL2 + OpenGL3) que se conecta al servidor IPC
 * del debug companion y muestra en tiempo real las métricas de una app
 * instrumentada, con controles para CHECK, LEAK_REPORT y SET_DBG_LEVEL.
 *
 * Dependencias (host, no contenedor KOS):
 *   - SDL2 dev:  sudo apt install libsdl2-dev
 *   - OpenGL/GL headers del sistema
 *
 * Uso: ramview_gui [socket_path]
 */

#include <cstdio>
#include <cstring>
#include <cstdint>

#include <SDL.h>
#include <SDL_opengl.h>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"

#include "ramview_client.h"

static int  g_fd        = -1;
static bool g_connected = false;

struct Stats {
	ramcast_ipc_pong_t    pong;
	ramcast_ipc_metrics_t met;
	bool has_pong, has_met;
};

static bool rv_poll(Stats &s)
{
	if (g_fd < 0) return false;

	/* PING a menos que ya tengamos handshake */
	if (!s.has_pong) {
		uint8_t buf[256];
		if (rv_send(g_fd, RC_IPC_REQ_PING, NULL, 0) != 0) return false;
		if (rv_recv_type(g_fd, RC_IPC_RESP_PONG, buf, sizeof(buf)) < 0) return false;
		memcpy(&s.pong, buf, sizeof(s.pong));
		s.has_pong = true;
		return true;
	}

	/* Métricas */
	uint8_t buf[1024];
	if (rv_send(g_fd, RC_IPC_REQ_GET_METRICS, NULL, 0) != 0) return false;
	int n = rv_recv_type(g_fd, RC_IPC_RESP_METRICS, buf, sizeof(buf));
	if (n < 0) return false;
	memcpy(&s.met, buf, sizeof(s.met));
	s.has_met = true;
	return true;
}

static void draw_overview(Stats &s)
{
	ImGui::Begin("RAMView - Overview");
	if (!g_connected) {
		ImGui::TextDisabled("Not connected.");
		ImGui::End();
		return;
	}
	ImGui::Text("connected to app (debug flags 0x%x)", g_fd >= 0 ? s.pong.dbg_flags : 0);
	if (s.has_pong) {
		ImGui::Text("protocol v%u", s.pong.proto_version);
	}
	if (s.has_met) {
		const ramcast_ipc_metrics_t &m = s.met;
		ImGui::Separator();
		ImGui::Text("Islands        : %u",    m.island_count);
		ImGui::Text("Live allocs    : %u",    m.live_allocs);
		ImGui::Text("Pool total     : %llu bytes", (unsigned long long)m.bytes_total);
		ImGui::Text("Pool used      : %llu bytes", (unsigned long long)m.bytes_used);
		ImGui::Text("Pool free      : %llu bytes", (unsigned long long)m.bytes_free);
		ImGui::Text("Max free block : %u bytes",   m.max_frag_size);
		ImGui::Separator();
		if (ImGui::BeginTable("frag", 2)) {
			static const char *labels[] = {"<128B","<1K","<4K","<16K","<64K","<256K","<1M",">=1M"};
			ImGui::TableSetupColumn("bin"); ImGui::TableSetupColumn("count");
			ImGui::TableHeadersRow();
			for (int i = 0; i < 8; i++) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(labels[i]);
				ImGui::TableSetColumnIndex(1); ImGui::Text("%u", (unsigned)m.fragment_bins[i]);
			}
			ImGui::EndTable();
		}
	}
	ImGui::End();
}

/* --- Estado de leaks capturado desde la GUI --- */
#define RV_LEAKS_CAP 64
struct LeaksState {
	ramcast_ipc_leak_t items[RV_LEAKS_CAP];
	char file[RV_LEAKS_CAP][64];
	int  count;
	bool requested;
};
static LeaksState g_leaks;

static void rv_fetch_leaks(void)
{
	g_leaks.count = 0;
	g_leaks.requested = true;
	if (g_fd < 0) return;

	uint8_t buf[RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t)
	            + RC_IPC_LEAK_STRPOOL];
	if (rv_send(g_fd, RC_IPC_REQ_LEAK_REPORT, NULL, 0) != 0) return;
	int ln = rv_recv_type(g_fd, RC_IPC_RESP_LEAK, buf, sizeof(buf));
	if (ln < 0) return;

	size_t str_off = RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t);
	int n = (ln > (int)str_off)
		? RV_LEAKS_CAP
		: ln / (int)sizeof(ramcast_ipc_leak_t);
	if (n > RV_LEAKS_CAP) n = RV_LEAKS_CAP;
	for (int i = 0; i < n; i++) {
		memcpy(&g_leaks.items[i], buf + i * sizeof(ramcast_ipc_leak_t),
		       sizeof(ramcast_ipc_leak_t));
		uint32_t off = g_leaks.items[i].file_off;;
		if (off && off < (uint32_t)ln && off < sizeof(buf))
			snprintf(g_leaks.file[i], sizeof(g_leaks.file[i]), "%s",
			         (const char *)(buf + off));
		else
			g_leaks.file[i][0] = '\0';
		g_leaks.count = i + 1;
	}
}

static void draw_leaks(void)
{
	ImGui::Begin("Leaks");
	if (ImGui::Button("Request leak report"))
		rv_fetch_leaks();
	ImGui::SameLine();
	ImGui::TextUnformatted(g_leaks.count ? "(fetched)" : "(empty)");
	ImGui::Separator();
	if (g_leaks.count) {
		if (ImGui::BeginTable("leaks", 4)) {
			ImGui::TableSetupColumn("File"); ImGui::TableSetupColumn("Line");
			ImGui::TableSetupColumn("Size"); ImGui::TableSetupColumn("Tag");
			ImGui::TableHeadersRow();
			for (int i = 0; i < g_leaks.count; i++) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::Text("%s", g_leaks.file[i][0] ? g_leaks.file[i] : "?");
				ImGui::TableSetColumnIndex(1);
				ImGui::Text("%u", g_leaks.items[i].line);
				ImGui::TableSetColumnIndex(2);
				ImGui::Text("%u", g_leaks.items[i].size);
				ImGui::TableSetColumnIndex(3);
				ImGui::Text("%u", g_leaks.items[i].tag);
			}
			ImGui::EndTable();
		}
	}
	ImGui::End();
}

static void draw_control(Stats &s)
{
	ImGui::Begin("Control");
	if (ImGui::Button("Refresh metrics")) {
		if (g_fd >= 0) { s.has_met = false; rv_poll(s); }
	}
	ImGui::SameLine();
	if (ImGui::Button("Mem_DebugCheck")) {
		uint8_t buf[256];
		if (g_fd >= 0) {
			rv_send(g_fd, RC_IPC_REQ_CHECK, NULL, 0);
			int n = rv_recv_type(g_fd, RC_IPC_RESP_CHECK, buf, sizeof(buf));
			if (n >= 0) {
				ramcast_ipc_check_t c; memcpy(&c, buf, sizeof(c));
				ImGui::OpenPopup(c.status ? "Check: CORRUPTION" : "Check: OK");
			}
		}
	}
	if (ImGui::BeginPopup("Check: OK")) { ImGui::Text("Integrity check passed."); ImGui::EndPopup(); }
	if (ImGui::BeginPopup("Check: CORRUPTION")) { ImGui::Text("Corruption detected!"); ImGui::EndPopup(); }

	if (ImGui::Button("Leak report"))
		rv_fetch_leaks();
	ImGui::Separator();
	int level = 2; /* default debug level slider target */
	ImGui::SliderInt("Debug level", &level, 0, 4);
	if (ImGui::Button("Set debug level") && g_fd >= 0) {
		ramcast_ipc_set_dbglevel_t l;
		l.dbg_flags = (uint32_t)(s.has_pong ? s.pong.dbg_flags : 0);
		l.log_level = level;
		uint8_t buf[16];
		rv_send(g_fd, RC_IPC_REQ_SET_DBG_LEVEL, &l, sizeof(l));
		rv_recv_type(g_fd, RC_IPC_RESP_ACK, buf, sizeof(buf));
	}
	ImGui::End();
}

int main(int argc, char **argv)
{
	const char *sock = (argc > 1) ? argv[1] : "/tmp/ramcast_test.sock";

	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 1;
	}

	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);

	SDL_Window *win = SDL_CreateWindow(
		"RAMView", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		1024, 700, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
	if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }

	SDL_GLContext gl = SDL_GL_CreateContext(win);
	SDL_GL_MakeCurrent(win, gl);
	SDL_GL_SetSwapInterval(1);

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui_ImplSDL2_InitForOpenGL(win, gl);
	ImGui_ImplOpenGL3_Init("#version 150");

	g_fd = rv_connect(sock);
	g_connected = (g_fd >= 0);
	Stats s; memset(&s, 0, sizeof(s));
	if (g_connected) rv_poll(s);

	bool running = true;
	while (running) {
		SDL_Event ev;
		while (SDL_PollEvent(&ev)) {
			ImGui_ImplSDL2_ProcessEvent(&ev);
			if (ev.type == SDL_QUIT) running = false;
		}

		ImGui_ImplOpenGL3_NewFrame();
		ImGui_ImplSDL2_NewFrame();
		ImGui::NewFrame();

		static bool auto_refresh = true;
		if (auto_refresh && g_connected) rv_poll(s);

		ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
		draw_overview(s);
		draw_control(s);
		draw_leaks();

		ImGui::Begin("Connection");
		ImGui::Text("socket: %s", sock);
		ImGui::Checkbox("auto refresh", &auto_refresh);
		ImGui::End();

		ImGui::Render();
		int dw, dh;
		SDL_GL_GetDrawableSize(win, &dw, &dh);
		glViewport(0, 0, dw, dh);
		glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
		SDL_GL_SwapWindow(win);
	}

	if (g_fd >= 0) close(g_fd);
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplSDL2_Shutdown();
	ImGui::DestroyContext();
	SDL_GL_DeleteContext(gl);
	SDL_DestroyWindow(win);
	SDL_Quit();
	return 0;
}