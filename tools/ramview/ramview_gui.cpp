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
#include <csignal>
#include <cfloat>
#include <fcntl.h>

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
		int r = rv_recv_type_nb(g_fd, RC_IPC_RESP_PONG, buf, sizeof(buf), 50);
		if (r < 0) return false;          /* desconectado */
		if (r == 0) return true;          /* aún sin datos; reintentar luego */
		memcpy(&s.pong, buf, sizeof(s.pong));
		s.has_pong = true;
		return true;
	}

	/* Métricas */
	uint8_t buf[1024];
	if (rv_send(g_fd, RC_IPC_REQ_GET_METRICS, NULL, 0) != 0) return false;
	int r = rv_recv_type_nb(g_fd, RC_IPC_RESP_METRICS, buf, sizeof(buf), 50);
	if (r < 0) return false;              /* desconectado */
	if (r == 0) return true;              /* aún sin datos; no actualizar aún */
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
	int ln = rv_recv_type_nb(g_fd, RC_IPC_RESP_LEAK, buf, sizeof(buf), 200);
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

/* --- Panel MemTree: árbol jerárquico de memoria (Fase 2) --- */
#define RV_TREE_CAP 256
struct TreeState {
	ramcast_ipc_node_t nodes[RV_TREE_CAP];
	char name[RV_TREE_CAP][40];
	int  count;
	bool fetched;
	bool show_zero;
	bool auto_refresh;
	uint32_t last_ms;
};
static TreeState g_tree = { .auto_refresh = true };

/* --- Pico (peak) de uso por nodo, rastreado en la GUI. --- */
struct PeakSlot {
	uint64_t lo, hi, cap;   /* identidad del nodo (rango + capacidad) */
	uint64_t peak;          /* máximo `used` visto en esta sesión */
};
#define RV_PEAK_CAP 512
static PeakSlot g_peak[RV_PEAK_CAP];
static int      g_peak_count = 0;

/* actualiza el pico para un nodo y devuelve su valor. */
static uint64_t tree_peak_for(const ramcast_ipc_node_t *nd)
{
	uint64_t m = nd->used;
	for (int i = 0; i < g_peak_count; i++) {
		if (g_peak[i].lo == nd->addr_lo && g_peak[i].hi == nd->addr_hi &&
		    g_peak[i].cap == nd->cap) {
			if (nd->used > g_peak[i].peak)
				g_peak[i].peak = nd->used;
			return g_peak[i].peak;
		}
	}
	if (g_peak_count < RV_PEAK_CAP) {
		g_peak[g_peak_count].lo   = nd->addr_lo;
		g_peak[g_peak_count].hi   = nd->addr_hi;
		g_peak[g_peak_count].cap  = nd->cap;
		g_peak[g_peak_count].peak = nd->used;
		g_peak_count++;
	}
	return m;
}

static void tree_peak_reset(void)
{
	g_peak_count = 0;
}

/* cache del pico para el snapshot actual (evita re-scan en cada fila). */
static uint64_t g_tree_peak_cache[RV_TREE_CAP];

static void rv_fetch_tree(void)
{
	g_tree.count = 0;
	g_tree.fetched = false;
	if (g_fd < 0) return;

	uint8_t buf[RC_IPC_TREE_MAXNODES * sizeof(ramcast_ipc_node_t)
	            + RC_IPC_TREE_STRPOOL];
	if (rv_send(g_fd, RC_IPC_REQ_GET_TREE, NULL, 0) != 0) return;
	int ln = rv_recv_type_nb(g_fd, RC_IPC_RESP_TREE, buf, sizeof(buf), 50);
	if (ln < 0) return;      /* desconectado */
	if (ln == 0) return;     /* aún sin datos; el auto-refresh reintenta */
	g_tree.fetched = true;

	int n = 0;
	for (int i = 0; i < RV_TREE_CAP && i < (int)RC_IPC_TREE_MAXNODES; i++) {
		if ((i + 1) * (int)sizeof(ramcast_ipc_node_t) > ln)
			break;
		ramcast_ipc_node_t nd;
		memcpy(&nd, buf + i * sizeof(ramcast_ipc_node_t), sizeof(nd));
		if (nd.id != (uint32_t)i)   /* ids secuenciales: fin de cabeceras */
			break;
		g_tree.nodes[i] = nd;
		uint32_t off = nd.name_off;
		if (off && off < (uint32_t)ln && off < sizeof(buf))
			snprintf(g_tree.name[i], sizeof(g_tree.name[i]), "%s",
			         (const char *)(buf + off));
		else
			g_tree.name[i][0] = '\0';
		n++;
	}
	g_tree.count = n;
	for (int i = 0; i < n; i++)
		g_tree_peak_cache[i] = tree_peak_for(&g_tree.nodes[i]);
}

/* Tamaño legible (B/KB/MB). */
static const char *fmt_size(uint64_t b)
{
	static char s[24];
	if (b >= 1024ull * 1024)
		snprintf(s, sizeof(s), "%.2f MB", (double)b / (1024.0 * 1024.0));
	else if (b >= 1024)
		snprintf(s, sizeof(s), "%.1f KB", (double)b / 1024.0);
	else
		snprintf(s, sizeof(s), "%llu B", (unsigned long long)b);
	return s;
}

/* Color por kind: isl=verde, buf=cian, region=amarillo, resto=gris. */
static ImVec4 tree_kind_color(int kind)
{
	if (kind == RC_IPC_NODE_ISLAND) return ImVec4(0.4f, 0.9f, 0.5f, 1);
	if (kind == RC_IPC_NODE_BUFFER) return ImVec4(0.4f, 0.8f, 1.0f, 1);
	if (kind == RC_IPC_NODE_REGION) return ImVec4(0.9f, 0.8f, 0.3f, 1);
	return ImVec4(0.6f, 0.6f, 0.6f, 1);   /* resto */
}

/* Texto alineado a la derecha dentro de la celda de columna actual. */
static void tree_right_text(const char *txt)
{
	float w = ImGui::CalcTextSize(txt).x;
	float avail = ImGui::GetContentRegionAvail().x;
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w));
	ImGui::TextUnformatted(txt);
}

/* Rellena las columnas used/cap/free/%/barra de la fila actual. */
static void tree_row_metrics(const ramcast_ipc_node_t *nd, uint64_t peak,
                             const ImVec4 &col)
{
	double cap = (double)nd->cap;
	double frac = (cap > 0) ? (double)nd->used / cap : 0.0;
	if (frac > 1.0) frac = 1.0;
	char pct[16];
	if (cap > 0)
		snprintf(pct, sizeof(pct), "%.0f%%", 100.0 * (double)nd->used / cap);
	else
		snprintf(pct, sizeof(pct), "--");

	ImGui::TableSetColumnIndex(1); tree_right_text(fmt_size(nd->used));
	ImGui::TableSetColumnIndex(2); tree_right_text(fmt_size(nd->cap));
	ImGui::TableSetColumnIndex(3); tree_right_text(fmt_size(nd->free));
	ImGui::TableSetColumnIndex(4); tree_right_text(fmt_size(peak));
	ImGui::TableSetColumnIndex(5); tree_right_text(pct);
	ImGui::TableSetColumnIndex(6);
	ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
	ImGui::ProgressBar((float)frac, ImVec2(-FLT_MIN, 0), "");
	ImGui::PopStyleColor();
}

/* Render recursivo de un nodo y sus hijos (una fila por nodo en la tabla). */
static void tree_render_node(int id, bool show_zero)
{
	if (id >= g_tree.count)
		return;
	ramcast_ipc_node_t *nd = &g_tree.nodes[id];

	/* Ocultar nodos vacíos salvo que show_zero esté activo (presentación). */
	if (!show_zero && nd->used == 0 && nd->cap == 0 &&
	    nd->kind != RC_IPC_NODE_ISLAND)
		return;

	bool has_kids = false;
	for (int i = id + 1; i < g_tree.count; i++) {
		if (g_tree.nodes[i].parent_id == (uint32_t)id) {
			has_kids = true;
			break;
		}
	}

	char label[128];
	const char *nm = g_tree.name[id][0] ? g_tree.name[id] : "(sin nombre)";
	const char *pre =
		nd->kind == RC_IPC_NODE_BUFFER ? "[buf] " :
		nd->kind == RC_IPC_NODE_REGION ? "[reg] " :
		nd->kind == RC_IPC_NODE_UNNAMED ? "[res] " : "[isl] ";
	snprintf(label, sizeof(label), "%s%s##t%d", pre, nm, id);

	ImVec4 col = tree_kind_color((int)nd->kind);

	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::PushStyleColor(ImGuiCol_Text, col);
	if (has_kids) {
		if (ImGui::TreeNode(label)) {
			tree_row_metrics(nd, g_tree_peak_cache[id], col);
			for (int i = id + 1; i < g_tree.count; i++) {
				if (g_tree.nodes[i].parent_id == (uint32_t)id)
					tree_render_node(i, show_zero);
			}
			ImGui::TreePop();
		} else {
			tree_row_metrics(nd, g_tree_peak_cache[id], col);
		}
	} else {
		ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_Leaf
		                  | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		tree_row_metrics(nd, g_tree_peak_cache[id], col);
	}
	ImGui::PopStyleColor();
}

static void draw_tree(void)
{
	ImGui::Begin("MemTree");
	ImGui::Checkbox("auto refresh", &g_tree.auto_refresh);
	ImGui::SameLine();
	if (ImGui::Button("Request memory tree"))
		rv_fetch_tree();
	ImGui::SameLine();
	ImGui::Checkbox("show 0-size memory", &g_tree.show_zero);
	ImGui::SameLine();
	ImGui::TextUnformatted(g_tree.count ? "(fetched)" : "(empty)");
	if (g_tree.auto_refresh) {
		uint32_t t = SDL_GetTicks();
		if (g_tree.last_ms == 0 || t - g_tree.last_ms >= 500) {
			g_tree.last_ms = t;
			rv_fetch_tree();
		}
	}
	ImGui::Separator();
	if (g_tree.count &&
	    ImGui::BeginTable("memtree", 7,
	                      ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersV)) {
		ImGui::TableSetupColumn("Node", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Used", ImGuiTableColumnFlags_WidthFixed, 96);
		ImGui::TableSetupColumn("Cap", ImGuiTableColumnFlags_WidthFixed, 96);
		ImGui::TableSetupColumn("Free", ImGuiTableColumnFlags_WidthFixed, 96);
		ImGui::TableSetupColumn("Peak", ImGuiTableColumnFlags_WidthFixed, 96);
		ImGui::TableSetupColumn("%", ImGuiTableColumnFlags_WidthFixed, 52);
		ImGui::TableSetupColumn("Load", ImGuiTableColumnFlags_WidthFixed, 140);
		ImGui::TableHeadersRow();
		for (int i = 0; i < g_tree.count; i++) {
			if (g_tree.nodes[i].parent_id == 0xFFFFFFFFu)
				tree_render_node(i, g_tree.show_zero);
		}
		ImGui::EndTable();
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
			int n = rv_recv_type_nb(g_fd, RC_IPC_RESP_CHECK, buf, sizeof(buf), 200);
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
		rv_recv_type_nb(g_fd, RC_IPC_RESP_ACK, buf, sizeof(buf), 200);
	}
	ImGui::End();
}

int main(int argc, char **argv)
{
	const char *sock = (argc > 1) ? argv[1] : "/tmp/ramcast_test.sock";

	/* Si el server cierra el socket (app termina), no matar la GUI. */
	signal(SIGPIPE, SIG_IGN);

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
	if (g_fd >= 0) {
		int fl = fcntl(g_fd, F_GETFL, 0);
		fcntl(g_fd, F_SETFL, fl | O_NONBLOCK);
	}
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
		static uint32_t s_last_try = 0;
		const uint32_t now = SDL_GetTicks();

		if (g_connected) {
			if (auto_refresh && !rv_poll(s)) {
				/* El server se desconectó (app crasheó/terminó). */
				if (g_fd >= 0) { close(g_fd); g_fd = -1; }
				g_connected = false;
				rv_rgot = rv_rpos = 0;
				s.has_pong = s.has_met = false;
				g_tree.count = g_tree.fetched = 0;
				g_leaks.count = 0;
				tree_peak_reset();
				s_last_try = now;
			}
		} else if (now - s_last_try >= 1000) {
			/* Reconexión automática (1 Hz) mientras el server esté caído. */
			s_last_try = now;
			int fd = rv_connect(sock);
			if (fd >= 0) {
				int fl = fcntl(fd, F_GETFL, 0);
				fcntl(fd, F_SETFL, fl | O_NONBLOCK);
				g_fd = fd;
				g_connected = true;
				rv_rgot = rv_rpos = 0;
				s.has_pong = s.has_met = false;
				g_tree.count = g_tree.fetched = 0;
				g_leaks.count = 0;
				tree_peak_reset();
				rv_poll(s);
			}
		}

		ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
		draw_overview(s);
		draw_control(s);
		draw_leaks();
		draw_tree();

		ImGui::Begin("Connection");
		ImGui::Text("socket: %s", sock);
		ImGui::TextUnformatted(g_connected ? "status: connected"
		                                  : "status: not connected");
		ImGui::SameLine();
		if (ImGui::Button("Reconnect") && !g_connected) {
			if (g_fd >= 0) { close(g_fd); g_fd = -1; }
			g_connected = false;
			s.has_pong = s.has_met = false;
			g_tree.count = g_tree.fetched = 0;
			g_leaks.count = 0;
			tree_peak_reset();
			s_last_try = 0;   /* reintento inmediato en el próximo frame */
		}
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