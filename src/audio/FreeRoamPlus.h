#pragma once

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <vector>

namespace FreeRoamPlus {
enum Kind { Radio, Ped, Police };
struct Voice {
	int id = -1, ms = 0;
	unsigned serial = 0;
};
struct Frame {
	Voice radio, ped, police;
};
Frame Sample();

struct Cue {
	int key, begin, end;
	uint16_t line[224];
};

inline void Convert(uint16_t *out, size_t capacity, const char *src)
{
	// GTA III's FONT_BANK uses the same character indices as spanish.gxt.
	const unsigned char *p = (const unsigned char *)src;
	uint16_t *first = out;
	while (*p && capacity > 1) {
		unsigned c = *p++;
		if (c >= 128) {
			if ((c == 0xc2 || c == 0xc3) && (*p & 192) == 128) {
				c = (c - 192) * 64 + (*p++ & 63);
				if (c == 0xa1 || c == 0xbf) continue;
				const unsigned char latin[] = {193,201,205,211,218,220,225,233,237,243,250,252,209,241};
				const unsigned char font[] = {129,135,139,143,147,149,152,158,162,166,170,172,173,174};
				size_t i = 0;
				while (i < sizeof(latin) && latin[i] != c) i++;
				c = i < sizeof(latin) ? font[i] : '?';
			} else if (c == 204 && *p == 131 && out != first && (out[-1] == 'N' || out[-1] == 'n')) {
				out[-1] = out[-1] == 'N' ? 173 : 174;
				++p;
				continue;
			} else {
				if (c == 226 && p[0] == 128 && p[1] == 153) c = '\'';
				else c = '-';
				while ((*p & 192) == 128) ++p;
			}
		}
		if (c < 32 || c == '~') c = ' ';
		*out++ = c;
		capacity--;
	}
	*out = 0;
}

struct Table {
	std::vector<Cue> cues;

	void Read(FILE *file, bool speakers = false)
	{
		cues.clear();
		char row[2048];
		while (fgets(row, sizeof(row), file)) {
			char *field[6] = {row};
			row[strcspn(row, "\r\n")] = 0;
			int n = 1;
			for (char *p = row; *p && n < 6; ++p)
				if (*p == '\t') { *p = 0; field[n++] = p + 1; }
			if (n < 5 || !field[4][0]) continue;
			int kind = !strcmp(row,"radio") ? Radio : !strcmp(row,"police") ? Police : !strcmp(row,"ped") ? Ped : -1;
			Cue cue = {};
			int id;
			char extra;
			if (kind < 0 || sscanf(field[1], "%5d%c", &id, &extra) != 1 || id < 0 || id > 9999 ||
			    sscanf(field[2], "%9d%c", &cue.begin, &extra) != 1 || cue.begin < 0 ||
			    sscanf(field[3], "%9d%c", &cue.end, &extra) != 1 || cue.end <= cue.begin) continue;
			cue.key = kind * 10000 + id;
			char text[2304];
			const char *label = n == 6 ? field[5] : "";
            if (kind == Radio && speakers && !*label) {
                // The original streams have no per-speaker metadata.
                static const char *stations[] = {"Head Radio", "Double Clef FM", "K-JAH", "Rise FM",
                    "Lips 106", "Game Radio", "MSX FM", "Flashback FM", "Chatterbox"};
                if (id < 9) label = stations[id];
                else if (id == 10) label = "LCPD";
            }
            if ((kind == Ped || (kind == Radio && speakers)) && *label)
                snprintf(text, sizeof(text), "%.64s: %s", label, field[4]);
			else snprintf(text, sizeof(text), "%s", field[4]);
			Convert(cue.line, 224, text);
			if (*cue.line) cues.push_back(cue);
		}
		std::sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) {
			return a.key < b.key || (a.key == b.key && a.begin < b.begin);
		});
	}

	const Cue *Find(Kind kind, int id, int ms, int shown) const
	{
		if (id < 0 || ms < 0) return nullptr;
		const int key = kind * 10000 + id;
		size_t lo = 0, hi = cues.size();
		while (lo < hi) {
			size_t mid = (lo + hi) / 2;
			const Cue &c = cues[mid];
			if (c.key < key || (c.key == key && c.begin <= ms)) lo = mid + 1;
			else hi = mid;
		}
		if (!lo || cues[lo-1].key != key) return nullptr;
		const Cue &c = cues[lo-1];
		if (ms < c.end || (shown == c.begin && lo < cues.size() &&
		    cues[lo].key == key && cues[lo].begin - c.end <= 180)) return &c;
		return nullptr;
	}
};

struct Clock {
	int id = -1, last = 0, shown = -1, skipped = -1;
	unsigned serial = 0;
	const Cue *At(const Table &table, Kind kind, Voice voice)
	{
		bool tune = id != voice.id || serial != voice.serial || voice.ms < last - 180;
		if (tune) {
			id = voice.id;
			serial = voice.serial;
			shown = skipped = -1;
		}
		last = tune || voice.ms > last ? voice.ms : last;
		auto c = table.Find(kind, id, last, shown);
		if (!c) return nullptr;
		if (kind == Radio && tune && last > c->begin && c->end - last < 350) skipped = c->begin;
		if (skipped == c->begin) return nullptr;
		shown = c->begin;
		return c;
	}
};

struct Dispatch {
	uint16_t words[128] = {};
	size_t length = 0, adjectives = 0;
	void Reset() { length = adjectives = 0; words[0] = 0; }

	void Append(int id, const uint16_t *fragment, bool spanish)
	{
		size_t n = 0;
		while (fragment[n] && n < 120) ++n;
		if (id <= 191 || id == 243 || length + n > 90) Reset();
		// The scanner sends "dark", "blue", "van". Insert each new word
		// before the previous adjectives in Spanish: "furgon azul oscuro".
		const bool insert = spanish && id >= 248 && id <= 279;
		if (!insert) adjectives = 0;
		size_t at = length - adjectives;
		bool space = at && words[at-1] != '-';
		size_t step = n + (space ? 1 : 0);
		if (adjectives && !at) ++step;
		memmove(words + at + step, words + at, (adjectives + 1) * sizeof(words[0]));
		if (space) words[at++] = ' ';
		memcpy(words + at, fragment, n * sizeof(words[0]));
		if (adjectives && !at) words[n] = ' ';
		length += step;
		adjectives = insert && id < 261 ? adjectives + step : 0;
	}
};

struct Fade {
	unsigned start = 0, last = 0;
	bool active = false;
	unsigned Alpha(unsigned now)
	{
		if (!active || now - last > 240) start = now;
		active = true;
		last = now;
		return now - start >= 90 ? 255 : 165 + now - start;
	}
};
}
