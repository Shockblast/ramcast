/*
 * ramview_gui.cpp - RAMView remote memory monitor (Desktop UI).
 *
 * Dear ImGui GUI (SDL2 + OpenGL3 backend) that connects to the IPC server
 * of the debug companion and shows, in real time, the metrics of an
 * instrumented app, with controls for CHECK, LEAK_REPORT and SET_DBG_LEVEL.
 *
 * Dependencies (host, not KOS container):
 *   - SDL2 dev:  sudo apt install libsdl2-dev
 *   - System OpenGL/GL headers
 *
 * Usage: ramview_gui [socket_path]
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

static rv_mailbox_t g_mb;

struct Stats {
	ramcast_ipc_pong_t    pong;
	ramcast_ipc_metrics_t met;
	bool has_pong, has_met;
};

/* Consume a complete response slot, if present, into `dst`.
 * Returns true when a new value was applied. */
static bool rv_take(rv_slot_t *slot, void *dst, size_t sz)
{
	if (!slot->valid) return false;
	memcpy(dst, slot->data, sz);
	slot->valid = 0;
	return true;
}

/* Called every frame: drains the socket non-blocking, routes each complete
 * response into its mailbox slot and applies the ones the GUI wants, then
 * issues any periodic request. Returns false only on disconnect.
 *
 * Request pacing (anti-flood): PING at most every 500 ms until the handshake
 * completes, GET_METRICS at most every 100 ms (10 Hz) while auto-refresh is
 * on. The server is single-connection with a bounded TX queue; spraying one
 * request per render frame (~60 Hz) saturates it under Quake-like churn and
 * evicts the very responses the GUI waits for. */
#define RV_PING_MIN_INTERVAL_MS 500u
#define RV_METRICS_MIN_INTERVAL_MS 100u
static bool rv_poll(Stats &s, bool do_metrics)
{
	if (g_fd < 0) return false;
	int dr = rv_drain(g_fd, &g_mb);
	if (dr < 0) return false;             /* disconnect */

	static uint32_t s_last_ping_ms = 0;
	static uint32_t s_last_met_ms = 0;
	uint32_t now = SDL_GetTicks();

	/* Handshake first: keep asking for PONG until it arrives. */
	if (!s.has_pong) {
		if (g_mb.pong.valid) {
			if (rv_take(&g_mb.pong, &s.pong, sizeof(s.pong)))
				s.has_pong = true;
		} else if (now - s_last_ping_ms >= RV_PING_MIN_INTERVAL_MS) {
			int r = rv_send(g_fd, RC_IPC_REQ_PING, NULL, 0);
			if (r < 0) return false;          /* real disconnect */
			if (r == 0) s_last_ping_ms = now;
		}
	}

	/* Metrics stream; skipped when the user disabled auto refresh. */
	if (s.has_pong && do_metrics) {
		if (g_mb.metrics.valid)
			if (rv_take(&g_mb.metrics, &s.met, sizeof(s.met)))
				s.has_met = true;
		if (now - s_last_met_ms >= RV_METRICS_MIN_INTERVAL_MS) {
			int r = rv_send(g_fd, RC_IPC_REQ_GET_METRICS, NULL, 0);
			if (r < 0) return false;              /* real disconnect */
			if (r == 0) s_last_met_ms = now;
		}
	}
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

/* --- Leak state captured from the GUI --- */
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
	g_leaks.requested = true;
	if (g_fd < 0) return;

	/* Send the request now; the reply is routed by the mailbox in the next
	 * rv_poll and parsed there (rv_take_leaks). */
	if (rv_send(g_fd, RC_IPC_REQ_LEAK_REPORT, NULL, 0) < 0)
		g_leaks.requested = false;
}

/* Parse a RESP_LEAK payload into the leak state (if the slot has one
 * waiting). Returns true when new data was applied. */
static bool rv_take_leaks(void)
{
	rv_slot_t *slot = &g_mb.leak;
	if (!slot->valid) return false;
	const int ln = (int)slot->len;
	const uint8_t *buf = slot->data;

	size_t str_off = RC_IPC_LEAK_MAX * sizeof(ramcast_ipc_leak_t);
	int cap = (ln > (int)str_off) ? RV_LEAKS_CAP : ln / (int)sizeof(ramcast_ipc_leak_t);
	if (cap > RV_LEAKS_CAP) cap = RV_LEAKS_CAP;
	g_leaks.count = 0;
	for (int i = 0; i < cap; i++) {
		memcpy(&g_leaks.items[i], buf + i * sizeof(ramcast_ipc_leak_t),
		       sizeof(ramcast_ipc_leak_t));
		uint32_t off = g_leaks.items[i].file_off;
		if (off && off < (uint32_t)ln && off < (uint32_t)RV_SLOT_MAX)
			snprintf(g_leaks.file[i], sizeof(g_leaks.file[i]), "%s",
			         (const char *)(buf + off));
		else
			g_leaks.file[i][0] = '\0';
		g_leaks.count = i + 1;
	}
	slot->valid = 0;
	return true;
}

static void draw_leaks(void)
{
	ImGui::Begin("Leaks");
	if (ImGui::Button("Request leak report")) {
		g_leaks.count = 0;
		rv_fetch_leaks();
	}
	rv_take_leaks();
	ImGui::SameLine();
	ImGui::TextUnformatted(g_leaks.requested ? (g_leaks.count ? "(fetched)" : "(waiting...)") : "(idle)");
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

/* --- MemTree panel: hierarchical named-memory tree (Phase 2) --- */
#define RV_TREE_CAP 256
#define RV_TREE_MIN_INTERVAL_MS 500u /* 2 Hz, matches server tree throttle */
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

/* --- Per-node usage peak (tracked in the GUI) --- */
struct PeakSlot {
	uint64_t lo, hi, cap;   /* identidad del nodo (rango + capacidad) */
	uint64_t peak;          /* máximo `used` visto en esta sesión */
};
#define RV_PEAK_CAP 512
static PeakSlot g_peak[RV_PEAK_CAP];
static int      g_peak_count = 0;

/* update the peak for a node and return its value. */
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

/* peak cache for the current snapshot (avoids re-scan per row). */
static uint64_t g_tree_peak_cache[RV_TREE_CAP];

static void rv_fetch_tree(void)
{
	if (g_fd < 0) return;
	/* Send the request now; the reply is routed by the mailbox in the next
	 * rv_poll and parsed there (rv_take_tree). Never blocks the render loop. */
	rv_send(g_fd, RC_IPC_REQ_GET_TREE, NULL, 0);
}

/* Parse a RESP_TREE payload into the tree state (if the slot has one
 * waiting). Returns true when new data was applied. */
static bool rv_take_tree(void)
{
	rv_slot_t *slot = &g_mb.tree;
	if (!slot->valid) return false;
	const int ln = (int)slot->len;
	const uint8_t *buf = slot->data;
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
		if (off && off < (uint32_t)ln && off < (uint32_t)RV_SLOT_MAX)
			snprintf(g_tree.name[i], sizeof(g_tree.name[i]), "%s",
			         (const char *)(buf + off));
		else
			g_tree.name[i][0] = '\0';
		n++;
	}
	g_tree.count = n;
	for (int i = 0; i < n; i++)
		g_tree_peak_cache[i] = tree_peak_for(&g_tree.nodes[i]);
	slot->valid = 0;
	return true;
}

/* Readable size (B/KB/MB). */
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

/* Color per kind: isl=green, buf=cyan, region=yellow, rest=gray. */
static ImVec4 tree_kind_color(int kind)
{
	if (kind == RC_IPC_NODE_ISLAND) return ImVec4(0.4f, 0.9f, 0.5f, 1);
	if (kind == RC_IPC_NODE_BUFFER) return ImVec4(0.4f, 0.8f, 1.0f, 1);
	if (kind == RC_IPC_NODE_REGION) return ImVec4(0.9f, 0.8f, 0.3f, 1);
	return ImVec4(0.6f, 0.6f, 0.6f, 1);   /* resto */
}

/* Text right-aligned within the current column cell. */
static void tree_right_text(const char *txt)
{
	float w = ImGui::CalcTextSize(txt).x;
	float avail = ImGui::GetContentRegionAvail().x;
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w));
	ImGui::TextUnformatted(txt);
}

/* Fill the used/cap/free/%/bar columns of the current row. */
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

/* Recursive render of a node and its children (one row per node). */
static void tree_render_node(int id, bool show_zero)
{
	if (id >= g_tree.count)
		return;
	ramcast_ipc_node_t *nd = &g_tree.nodes[id];

	/* Hide empty nodes unless show_zero is on (presentation). */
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
	rv_take_tree();
	ImGui::SameLine();
	ImGui::Checkbox("show 0-size memory", &g_tree.show_zero);
	ImGui::SameLine();
	ImGui::TextUnformatted(g_tree.count ? "(fetched)" : "(empty)");
	if (g_tree.auto_refresh) {
		uint32_t t = SDL_GetTicks();
		if (g_tree.last_ms == 0 || t - g_tree.last_ms >= RV_TREE_MIN_INTERVAL_MS) {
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
		if (g_fd >= 0) { s.has_met = false; s.has_pong = false; }
	}
	ImGui::SameLine();
	if (ImGui::Button("Mem_DebugCheck")) {
		if (g_fd >= 0)
			rv_send(g_fd, RC_IPC_REQ_CHECK, NULL, 0);
	}
	if (g_mb.check.valid) {
		ramcast_ipc_check_t c;
		memcpy(&c, g_mb.check.data, sizeof(c));
		g_mb.check.valid = 0;
		ImGui::OpenPopup(c.status ? "Check: CORRUPTION" : "Check: OK");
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
		rv_send(g_fd, RC_IPC_REQ_SET_DBG_LEVEL, &l, sizeof(l));
	}
	ImGui::End();
}

int main(int argc, char **argv)
{
	const char *sock = (argc > 1) ? argv[1] : "/tmp/ramcast_test.sock";

	/* If the server closes the socket (app exits), do not kill the GUI. */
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
	if (g_connected) rv_poll(s, true);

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
			if (!rv_poll(s, auto_refresh)) {
				/* The server disconnected (app crashed/exited). */
				if (g_fd >= 0) { close(g_fd); g_fd = -1; }
				g_connected = false;
				rv_stream_reset(&g_mb);
				s.has_pong = s.has_met = false;
				g_tree.count = g_tree.fetched = 0;
				g_tree.last_ms = 0;
				g_leaks.count = g_leaks.requested = 0;
				tree_peak_reset();
				s_last_try = now;
			}
		} else if (now - s_last_try >= 1000) {
			/* Auto-reconnect (1 Hz) while the server is down. */
			s_last_try = now;
			int fd = rv_connect(sock);
			if (fd >= 0) {
				int fl = fcntl(fd, F_GETFL, 0);
				fcntl(fd, F_SETFL, fl | O_NONBLOCK);
				g_fd = fd;
				g_connected = true;
				rv_stream_reset(&g_mb);
				s.has_pong = s.has_met = false;
				g_tree.count = g_tree.fetched = 0;
				g_tree.last_ms = 0;
				g_leaks.count = g_leaks.requested = 0;
				tree_peak_reset();
				rv_poll(s, true);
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
			rv_stream_reset(&g_mb);
			s.has_pong = s.has_met = false;
			g_tree.count = g_tree.fetched = 0;
			g_tree.last_ms = 0;
			g_leaks.count = g_leaks.requested = 0;
			tree_peak_reset();
			s_last_try = 0;   /* reintento inmediato en el próximo frame */
		}
		ImGui::SameLine();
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