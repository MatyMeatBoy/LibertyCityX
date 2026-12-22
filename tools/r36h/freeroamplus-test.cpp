// c++ -std=c++17 tools/r36h/freeroamplus-test.cpp -o /tmp/frp && /tmp/frp
#include "../../src/audio/FreeRoamPlus.h"
#include <cassert>
#include <string>

using namespace FreeRoamPlus;
using Line = std::basic_string<uint16_t>;

static Line Encode(const char *s)
{
	uint16_t out[224];
	Convert(out, 224, s);
	return out;
}

int main(int argc, char **argv)
{
	assert(Encode("¿Niño? ¡SEÑOR!") == Line({'N','i',174,'o','?',' ','S','E',173,'O','R','!'}));
	assert(Encode("N\xcc\x83n\xcc\x83") == Line({173,174}));
	assert(Encode("~r~") == Line({' ','r',' '}));
	assert(Encode("\xcc\x83").size() == 1);
	FILE *f = tmpfile();
	assert(f);
	fputs("radio\t1\t0\t1000\tUno\tDJ\nradio\t1\t1160\t2200\tDos\n"
	      "radio\t1\t3000\t3500\tTres\nradio\t10\t0\t600\tCentral\n"
	      "ped\t459\t0\t1000\tAlto!\npolice\t189\t0\t300\tTenemos un\tCentral\n"
	      "ped\t5\t100\t0\tBad\nradio\t1\t0\tbad\tBad\n", f);
	rewind(f);
	Table table;
	table.Read(f);
    assert(table.Find(Radio, 1, 0, -1)->line[0] == 'U');
    rewind(f);
    table.Read(f, true);
    assert(Line(table.Find(Radio, 1, 1160, -1)->line) == Encode("Double Clef FM: Dos"));
    fclose(f);
	assert(table.cues.size() == 6);
	Clock station, street;
	assert(station.At(table, Radio, {1, 100, 1})->line[0] == 'D');
	assert(street.At(table, Ped, {459, 55, 2}));
	assert(table.Find(Police, 189, 100, -1)->line[0] == 'T');
	assert(station.At(table, Radio, {1, 1159, 1})->begin == 0);
	assert(station.At(table, Radio, {1, 1160, 1})->begin == 1160);
	assert(station.At(table, Radio, {1, 1100, 1})->begin == 1160);
	assert(!station.At(table, Radio, {1, 2200, 1}));
	assert(!station.At(table, Radio, {10, 355, 3}));
	assert(station.At(table, Radio, {10, 0, 4}));
	assert(!station.At(table, Radio, {}));
	assert(!station.At(table, Radio, {1, 1020, 5}));
	Dispatch d;
	d.Append(189, Encode("Tenemos un").c_str(), true);
	d.Append(192, Encode("10-").c_str(), true);
	d.Append(194, Encode("11").c_str(), true);
	assert(Line(d.words) == Encode("Tenemos un 10-11"));
	d.Append(243, Encode("Sospechoso").c_str(), true);
	d.Append(246, Encode("en un").c_str(), true);
	d.Append(258, Encode("oscuro").c_str(), true);
	d.Append(250, Encode("azul").c_str(), true);
	d.Append(262, Encode("furgón").c_str(), true);
	assert(Line(d.words) == Encode("Sospechoso en un furgón azul oscuro"));
	Fade fade;
	assert(fade.Alpha(0) == 165 && fade.Alpha(90) == 255 && fade.Alpha(150) == 255 && fade.Alpha(500) == 165);
	for (int i = 1; i < argc; ++i) {
		f = fopen(argv[i], "rb");
		assert(f);
		table.Read(f);
		fclose(f);
		assert(!table.cues.empty());
		for (auto &c : table.cues)
			assert(table.Find(Kind(c.key / 10000), c.key % 10000, c.begin, -1) == &c);
		printf("%zu cues OK\n", table.cues.size());
	}
}
