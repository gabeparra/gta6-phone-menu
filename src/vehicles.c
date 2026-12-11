#include "vehicles.h"
#include <stddef.h>

// Full GTA VI (PPSA38500 v01.002.001) 254-vehicle catalog organized into 11 sub-categories.
// 64-bit MurmurHash3 model hashes cross-referenced from voidgrain/vice-suite (Vehicles.h).

typedef struct {
    const char *name;
    uint16_t offset;
    uint16_t count;
} VehicleCatMeta;

static const VehicleCatMeta kVehicleCats[VEHICLE_CAT_COUNT] = {
    { "Super & Hyper", 0u, 11u },
    { "Sports & Tuners", 11u, 28u },
    { "Muscle", 39u, 24u },
    { "Classics & Sedans", 63u, 34u },
    { "SUVs & Pickups", 97u, 35u },
    { "Off-Road & Buggies", 132u, 23u },
    { "Motorcycles & Bikes", 155u, 24u },
    { "Aircraft & Helis", 179u, 24u },
    { "Boats & Airboats", 203u, 2u },
    { "Emergency & Military", 205u, 9u },
    { "Vans & Utility", 214u, 40u },
};

static const VehicleEntry kVehicles[VEHICLE_TOTAL_COUNT] = {
    // --- Super & Hyper (11) ---
    {   1u,  0u, 0u, 0xAB50F48174204E80ull, "Carbonizzare" },
    {   2u,  0u, 0u, 0xA7F6AF9F0637077Cull, "Cheetah 2" },
    {   3u,  0u, 0u, 0x96F79E5E3405B7E9ull, "Coquette 4" },
    {   4u,  0u, 0u, 0x9132B1FA6B156C7Cull, "Emerus" },
    {   5u,  0u, 0u, 0x53A3F4AE497E0C3Bull, "Furia" },
    {   6u,  0u, 0u, 0x541613F9417C82BAull, "Infernus 2" },
    {   7u,  0u, 0u, 0xFC18EF4CCE88602Dull, "Itali RSX" },
    {   8u,  0u, 0u, 0xC5DFEB180225A12Aull, "Tempesta" },
    {   9u,  0u, 0u, 0x98616824B640027Aull, "Thrax" },
    {  10u,  0u, 0u, 0xB6D4DCD1E5ACCBE0ull, "Vitello" },
    {  11u,  0u, 0u, 0xE2DB600C92AC9F01ull, "Zorrusso" },
    // --- Sports & Tuners (28) ---
    {  12u,  1u, 0u, 0x81C17FD1616D25F4ull, "Akane" },
    {  13u,  1u, 0u, 0xDA58F0E6EFC40711ull, "Animus" },
    {  14u,  1u, 0u, 0x4892BE1F9E76DE37ull, "Banshee" },
    {  15u,  1u, 0u, 0x2C2AED8CDC208C27ull, "Blista 2" },
    {  16u,  1u, 0u, 0xF061C09618DF81F2ull, "Comet 7" },
    {  17u,  1u, 0u, 0xD13C87879EDBAE35ull, "Comet Retro" },
    {  18u,  1u, 0u, 0xEAAF21F38026627Dull, "Coquette" },
    {  19u,  1u, 0u, 0x321B763D05866BADull, "Cypher" },
    {  20u,  1u, 0u, 0xE0E74980BEB45423ull, "Devanity" },
    {  21u,  1u, 0u, 0x23C17EE8ED35894Aull, "Drafter" },
    {  22u,  1u, 0u, 0x8EA8FC103C513F9Aull, "E-Boost" },
    {  23u,  1u, 0u, 0xD3A19CECE719C563ull, "Elegy" },
    {  24u,  1u, 0u, 0x4C4015FEB328AF2Cull, "Futo" },
    {  25u,  1u, 0u, 0x45F41128D3E3CCE2ull, "Growler" },
    {  26u,  1u, 0u, 0x910B1F8191B0BE04ull, "Jugular" },
    {  27u,  1u, 0u, 0xE37CF089BDAFE9F0ull, "Neon" },
    {  28u,  1u, 0u, 0xD97CB42A0C5CC67Dull, "Paragon" },
    {  29u,  1u, 0u, 0xF213540D1A44A7F7ull, "Penumbra" },
    {  30u,  1u, 0u, 0xAB82B7E169E2278Eull, "Penumbra FF" },
    {  31u,  1u, 0u, 0xF2126B1FE8E6E83Cull, "Raiden" },
    {  32u,  1u, 0u, 0x503D4B6178ED53FFull, "Schafter 3" },
    {  33u,  1u, 0u, 0xFC18BB001EEEAB2Full, "Schafter S" },
    {  34u,  1u, 0u, 0x4956E53AFB9AE09Aull, "Sentinel Classic 2" },
    {  35u,  1u, 0u, 0x370BE17E0B6B7ED5ull, "Sugoi" },
    {  36u,  1u, 0u, 0x17E47FD641C94862ull, "Sultan" },
    {  37u,  1u, 0u, 0xFD47A5EC186F2E11ull, "V-STR" },
    {  38u,  1u, 0u, 0xCAD62DB35E82D608ull, "Vectre" },
    {  39u,  1u, 0u, 0x460AE9E4BC7992D1ull, "Zion 2" },
    // --- Muscle (24) ---
    {  40u,  2u, 0u, 0x5E9E7A5F19DC7A1Aull, "Buccaneer" },
    {  41u,  2u, 0u, 0x4A107770FE63D53Aull, "Buffalo" },
    {  42u,  2u, 0u, 0x006FB8715D528CAEull, "Buffalo 6" },
    {  43u,  2u, 0u, 0x6B51DDE796318472ull, "Chino" },
    {  44u,  2u, 0u, 0xA6476A758597B199ull, "Deviant" },
    {  45u,  2u, 0u, 0x01A1AE9AB2380F78ull, "Dominator" },
    {  46u,  2u, 0u, 0xC9B18CF6B7CCF553ull, "Dominator 7" },
    {  47u,  2u, 0u, 0x72D7BF7ED381CA0Cull, "Dominator 9" },
    {  48u,  2u, 0u, 0x5C47104599AA0B25ull, "Dominator Classic" },
    {  49u,  2u, 0u, 0x1E4C5B339626C217ull, "Gauntlet 4" },
    {  50u,  2u, 0u, 0x89A0FB6C8537830Eull, "Gauntlet 5" },
    {  51u,  2u, 0u, 0xA8F68CE7E46E0D83ull, "Impaler 5" },
    {  52u,  2u, 0u, 0x263BED25BE0A4AFAull, "Impaler 6" },
    {  53u,  2u, 0u, 0x7D409A35DAD5745Bull, "Phoenix" },
    {  54u,  2u, 0u, 0x0BF60E4074345147ull, "Picador" },
    {  55u,  2u, 0u, 0xFD7543F31248CA3Aull, "Ruiner" },
    {  56u,  2u, 0u, 0xC5101D817A676095ull, "Slamvan" },
    {  57u,  2u, 0u, 0x48AE8B3AD2BCF538ull, "Stallion" },
    {  58u,  2u, 0u, 0x72439F02BA1A9AC3ull, "Transgressor" },
    {  59u,  2u, 0u, 0x3D45E1E69EC09232ull, "Tulip" },
    {  60u,  2u, 0u, 0x606B327520962239ull, "Tulip 2" },
    {  61u,  2u, 0u, 0x4D2A4F546914F0A4ull, "Vamos" },
    {  62u,  2u, 0u, 0x30034415462A23E1ull, "Vigero 3" },
    {  63u,  2u, 0u, 0x3A3B70BC9FAEDEE9ull, "Yosemite" },
    // --- Classics & Sedans (34) ---
    {  64u,  3u, 0u, 0x6CA96923A869BA29ull, "Arcturus" },
    {  65u,  3u, 0u, 0x3E06C57806FDECD2ull, "Asterope 2" },
    {  66u,  3u, 0u, 0xF2AE22B4FF884488ull, "Bogan" },
    {  67u,  3u, 0u, 0x08B52B6B0C6D8F2Cull, "Chavos XS" },
    {  68u,  3u, 0u, 0xD71B36A1BD18A62Cull, "Coquette 2" },
    {  69u,  3u, 0u, 0xB9B9435DF4F32CE5ull, "Declasse 500" },
    {  70u,  3u, 0u, 0x8DB3B5E206EACA67ull, "Emperor" },
    {  71u,  3u, 0u, 0x80E3E11FE143AFD4ull, "Erode" },
    {  72u,  3u, 0u, 0x096412BE222F408Bull, "Feroci" },
    {  73u,  3u, 0u, 0xD8AD81C94214C243ull, "FR36" },
    {  74u,  3u, 0u, 0x1A57DBC37E9F7092ull, "Greta" },
    {  75u,  3u, 0u, 0xD9B8ECE077B55D68ull, "Grouse" },
    {  76u,  3u, 0u, 0xD15B07BA93B816BDull, "Hermes" },
    {  77u,  3u, 0u, 0x2F81C06CC0A606B0ull, "Hustler" },
    {  78u,  3u, 0u, 0xF859BABFBA9680C7ull, "Intruder" },
    {  79u,  3u, 0u, 0x585D8E38D55ED8B4ull, "Iota" },
    {  80u,  3u, 0u, 0xEBFC100021CE01E2ull, "Lasso" },
    {  81u,  3u, 0u, 0xE72C86983FEF4C16ull, "Lowline" },
    {  82u,  3u, 0u, 0x7BC49229355A3150ull, "Mamba GT" },
    {  83u,  3u, 0u, 0x3FF96578A9E94CCEull, "Manana" },
    {  84u,  3u, 0u, 0xD955DFF62D34D472ull, "Merit LX" },
    {  85u,  3u, 0u, 0x071F190F26C024CCull, "Moocher" },
    {  86u,  3u, 0u, 0x3907B800D6180FB1ull, "PMP 700" },
    {  87u,  3u, 0u, 0x334A71C4C0F2E29Eull, "Primo" },
    {  88u,  3u, 0u, 0x72373068D9E0599Eull, "Stanier" },
    {  89u,  3u, 0u, 0xE5735C4129014981ull, "Stanier 55" },
    {  90u,  3u, 0u, 0xBF0A70C52349C98Full, "Stanier G2" },
    {  91u,  3u, 0u, 0x4491DD0C59FF2889ull, "Sungrazer" },
    {  92u,  3u, 0u, 0x973E6181F0D879DDull, "Tailgater 2" },
    {  93u,  3u, 0u, 0x2559BA9E0E35B891ull, "Trotter" },
    {  94u,  3u, 0u, 0xB30F87FE30CA5AC0ull, "Willard" },
    {  95u,  3u, 0u, 0xE35F4C932B2E9C3Full, "Windsor 2" },
    {  96u,  3u, 0u, 0x78BDE0055076A5DEull, "Woodland" },
    {  97u,  3u, 0u, 0x4D7D198C1208432Dull, "Wyman Kit Car" },
    // --- SUVs & Pickups (35) ---
    {  98u,  4u, 0u, 0x96CED66C211414EDull, "Aleutian" },
    {  99u,  4u, 0u, 0xF6A2671DB763F034ull, "Allander" },
    { 100u,  4u, 0u, 0x233129AD7F008CCFull, "Astron" },
    { 101u,  4u, 0u, 0xAC66DA55BED1EB5Full, "Baller 2" },
    { 102u,  4u, 0u, 0x40992EE4E6B8203Dull, "Baller 8" },
    { 103u,  4u, 0u, 0x81BDC927EE9C8D03ull, "Bison" },
    { 104u,  4u, 0u, 0x090032E09079F6FEull, "Bison 1800" },
    { 105u,  4u, 0u, 0x8F3AF4A6D6096AE5ull, "Bison 3800" },
    { 106u,  4u, 0u, 0x6034E585C058FD02ull, "Bison 4" },
    { 107u,  4u, 0u, 0x9F29DF31FB88898Full, "Bison 900" },
    { 108u,  4u, 0u, 0x5003005B5D442414ull, "Bobcat XL" },
    { 109u,  4u, 0u, 0x72FF33CB56CBAFCBull, "Caracara 4x4" },
    { 110u,  4u, 0u, 0xE10EC77986103679ull, "Cavalcade 3" },
    { 111u,  4u, 0u, 0xDEAC79748CD8CB2Cull, "Contender" },
    { 112u,  4u, 0u, 0x109C27150483CB0Full, "Dorado" },
    { 113u,  4u, 0u, 0x2E0B7176D1978A5Cull, "Dubsta" },
    { 114u,  4u, 0u, 0x65A46D35B8A9CFADull, "Ganado" },
    { 115u,  4u, 0u, 0x1226EFAFEE3CCE80ull, "Granger" },
    { 116u,  4u, 0u, 0xEAA63C6E490A96D5ull, "Granger 3600LX" },
    { 117u,  4u, 0u, 0x879E06ECBD2569E2ull, "Gresley XT" },
    { 118u,  4u, 0u, 0xDFEDAFE6AF0544CAull, "Jubilee" },
    { 119u,  4u, 0u, 0x0969E976D376E60Bull, "Landstalker 2" },
    { 120u,  4u, 0u, 0xB0BE6E84D970FC62ull, "Parkland" },
    { 121u,  4u, 0u, 0x4F973E5E23201EB3ull, "Patriot 3" },
    { 122u,  4u, 0u, 0xFDC2384703533C75ull, "Rancher" },
    { 123u,  4u, 0u, 0x98DF87F7F6F8963Dull, "Rebla GTS" },
    { 124u,  4u, 0u, 0x2C53994D504CB073ull, "Reclaimer" },
    { 125u,  4u, 0u, 0x272CFEA2B47C0A26ull, "Reclaimer Classic" },
    { 126u,  4u, 0u, 0x5414B212485DF7C9ull, "Sandking 4-Door" },
    { 127u,  4u, 0u, 0x0BC314DB3E5FF14Full, "Sandking XT" },
    { 128u,  4u, 0u, 0xA01897A6CC17886Aull, "Toros" },
    { 129u,  4u, 0u, 0xBCAF15C845737BDDull, "Vivanite" },
    { 130u,  4u, 0u, 0xB74B3DC9EF39491Eull, "Walton" },
    { 131u,  4u, 0u, 0x4BAA0F622BBAB2ADull, "XLS" },
    { 132u,  4u, 0u, 0x896C98E9E590C2EBull, "Yosemite 1500" },
    // --- Off-Road & Buggies (23) ---
    { 133u,  5u, 0u, 0xAE4C6DB4025AB2FEull, "Bandito" },
    { 134u,  5u, 0u, 0xE1548070616D0EAAull, "BF Injection 4" },
    { 135u,  5u, 0u, 0xF72D33977C9E3BBBull, "Blazer 4" },
    { 136u,  5u, 0u, 0x7859CDC26928CE2Dull, "Caddy" },
    { 137u,  5u, 0u, 0xB961DE72C18EDF77ull, "Caddy 2" },
    { 138u,  5u, 0u, 0xAEBBE86DFF3FAC68ull, "Crawler" },
    { 139u,  5u, 0u, 0x475005FA83394E3Eull, "Crusher" },
    { 140u,  5u, 0u, 0xC5D7B9CD1CA9D5DEull, "Digger" },
    { 141u,  5u, 0u, 0x10B562DEC1E138AAull, "Dominator Buggy" },
    { 142u,  5u, 0u, 0xB59FFDA014CF5C1Aull, "Golf Cart Hotrod" },
    { 143u,  5u, 0u, 0xFDF0D712CD97F52Cull, "Hellion" },
    { 144u,  5u, 0u, 0x42DC813EB4C33611ull, "Kamacho" },
    { 145u,  5u, 0u, 0x218ED6596DF2B209ull, "Marshall" },
    { 146u,  5u, 0u, 0xBFB1B6CF400D352Aull, "Mesa" },
    { 147u,  5u, 0u, 0xAB8A9425D879B1C4ull, "Montagne" },
    { 148u,  5u, 0u, 0xF8725D4D916C3935ull, "Montagne PU" },
    { 149u,  5u, 0u, 0xA50F1E0137DD851Full, "Montagne XL" },
    { 150u,  5u, 0u, 0x047F7E807B407545ull, "Outlaw" },
    { 151u,  5u, 0u, 0xE6D023B848F1A02Cull, "Rebel" },
    { 152u,  5u, 0u, 0x1798B68C10F9C5D6ull, "Riata" },
    { 153u,  5u, 0u, 0xFD9FB6022CD2E727ull, "Riata Classic" },
    { 154u,  5u, 0u, 0x4B82320CC5293143ull, "Verus" },
    { 155u,  5u, 0u, 0x37BBC46694970469ull, "Wastelander" },
    // --- Motorcycles & Bikes (24) ---
    { 156u,  6u, 0u, 0x303FCE14BF767611ull, "Alvino V1" },
    { 157u,  6u, 0u, 0x64C00B97DCD65192ull, "Aphid" },
    { 158u,  6u, 0u, 0x94A0AD092C470C9Dull, "Avarus" },
    { 159u,  6u, 0u, 0x70D54E4D43616BCBull, "BMX" },
    { 160u,  6u, 0u, 0x736D06980A834213ull, "Carbon RS" },
    { 161u,  6u, 0u, 0x0664E3ECEF2012C2ull, "Cliffhanger" },
    { 162u,  6u, 0u, 0xC90B5928E300DA7Full, "Cruiser" },
    { 163u,  6u, 0u, 0xBBE573F0B7DA49A8ull, "Double" },
    { 164u,  6u, 0u, 0xC63881012176A9D4ull, "Enduro" },
    { 165u,  6u, 0u, 0x87B6C9B709DD0B2Full, "Esskey" },
    { 166u,  6u, 0u, 0xC7F646CD87F9A2F4ull, "FCR" },
    { 167u,  6u, 0u, 0x3E6C5CF47EB6609Dull, "Lectro" },
    { 168u,  6u, 0u, 0x51FE21298AB08763ull, "Lombike" },
    { 169u,  6u, 0u, 0x502184DCCEADEC47ull, "Manchez" },
    { 170u,  6u, 0u, 0xA31EFFE428B7274Cull, "Nightblade 2" },
    { 171u,  6u, 0u, 0x036FE6FD0A3959A0ull, "Pulse Bike" },
    { 172u,  6u, 0u, 0x5CC62112F58B4E42ull, "Ragno" },
    { 173u,  6u, 0u, 0x10D323D555AC74DBull, "Sanchez" },
    { 174u,  6u, 0u, 0xB8A9409BD69C586Cull, "Scorcher" },
    { 175u,  6u, 0u, 0x074C429DDE950BC5ull, "SFB 1000" },
    { 176u,  6u, 0u, 0x72B512241F9BB986ull, "Shifter" },
    { 177u,  6u, 0u, 0x9E726DFFC8D22DECull, "Sovereign 107" },
    { 178u,  6u, 0u, 0xC6886898E7AAE4AFull, "Tribike" },
    { 179u,  6u, 0u, 0xABC6A0AF403D7B74ull, "Zombie Bobber" },
    // --- Aircraft & Helis (24) ---
    { 180u,  7u, 1u, 0xA10BB1F7EDA7D841ull, "216C Streamer" },
    { 181u,  7u, 1u, 0x1D2791CEE56C976Bull, "Annihilator" },
    { 182u,  7u, 1u, 0x964E35F77D2E6F77ull, "Buzzard" },
    { 183u,  7u, 1u, 0x27169B29EB40B641ull, "Cargobob" },
    { 184u,  7u, 1u, 0x785D0AEFE4DFABBBull, "Crake" },
    { 185u,  7u, 1u, 0xA44599A225B944EEull, "Duster" },
    { 186u,  7u, 1u, 0x01707A893E970344ull, "Duster 2" },
    { 187u,  7u, 1u, 0xA63BAA8E11CBBCFFull, "DZY 200" },
    { 188u,  7u, 1u, 0x82626DC593D0A997ull, "DZY 80" },
    { 189u,  7u, 1u, 0x719E595BD68E4625ull, "Jet" },
    { 190u,  7u, 1u, 0xC4B9356855245200ull, "Jet 2" },
    { 191u,  7u, 1u, 0x6C0088BE0B1440A1ull, "Lazer" },
    { 192u,  7u, 1u, 0xF9C61F0E90752BEDull, "Mallard" },
    { 193u,  7u, 1u, 0x67A1CBFE0ADDFD54ull, "Mammatus" },
    { 194u,  7u, 1u, 0x7261F9EAA39B720Eull, "Maverick" },
    { 195u,  7u, 1u, 0xA4E829B7E368EF47ull, "Nimbe" },
    { 196u,  7u, 1u, 0xE083106878133705ull, "Nimbus" },
    { 197u,  7u, 1u, 0x58FC7079F9A30ABAull, "Police Maverick" },
    { 198u,  7u, 1u, 0xA12D0ADFB58E0BC1ull, "Shamal" },
    { 199u,  7u, 1u, 0xC38702A78B32861Bull, "Shuttle" },
    { 200u,  7u, 1u, 0x1B71D2901009EB57ull, "SuperVolito" },
    { 201u,  7u, 1u, 0x82DB2B6C2C21A79Aull, "Swift" },
    { 202u,  7u, 1u, 0x8BE72B3190F3264Eull, "Valkyrie" },
    { 203u,  7u, 1u, 0xD1AC77F0E14DBC67ull, "Volatus" },
    // --- Boats & Airboats (2) ---
    { 204u,  8u, 0u, 0x71C465A140565342ull, "Jetmax" },
    { 205u,  8u, 0u, 0x1064EA864C37F874ull, "Swamp" },
    // --- Emergency & Military (9) ---
    { 206u,  9u, 0u, 0x3B0670BEA7102573ull, "Ambulance" },
    { 207u,  9u, 0u, 0x4987C27AFC041E6Dull, "Ambulance 2" },
    { 208u,  9u, 0u, 0x3E44C05A19E2EBBDull, "APC" },
    { 209u,  9u, 0u, 0x9F174535F0776A5Bull, "Fire Truck 2" },
    { 210u,  9u, 0u, 0x833F7939ECB6A4E3ull, "Rhino" },
    { 211u,  9u, 0u, 0x4F0A932DE35A0E73ull, "Ridgway" },
    { 212u,  9u, 0u, 0x0BB9FDEFC4BDE3DBull, "Riot" },
    { 213u,  9u, 0u, 0x2334AD44ED971FF4ull, "Schutzen" },
    { 214u,  9u, 0u, 0xBD6121AD56729DC4ull, "Stockade" },
    // --- Vans, Trucks & Utility (40) ---
    { 215u, 10u, 0u, 0xEEBAE6AD3830E800ull, "Airbus" },
    { 216u, 10u, 0u, 0xF5CCDB992CA0BFD0ull, "Airtug" },
    { 217u, 10u, 0u, 0xB1AABBE379E6C06Bull, "Benson" },
    { 218u, 10u, 0u, 0xDDEF8843112B2F92ull, "Biff" },
    { 219u, 10u, 0u, 0xFDA9BEA1D416F987ull, "Blast" },
    { 220u, 10u, 0u, 0xEFBDE46D13A6E565ull, "Boxville" },
    { 221u, 10u, 0u, 0x813B4B530E463889ull, "Brigade" },
    { 222u, 10u, 0u, 0xDB4399E43A1C19DEull, "Bulldozer" },
    { 223u, 10u, 0u, 0x6D2E53BDC0867BE1ull, "Burrito" },
    { 224u, 10u, 0u, 0x684A6B97B6B0AC27ull, "Bus 2" },
    { 225u, 10u, 0u, 0x04183F18C5BB63B7ull, "Bus 2 (Damaged)" },
    { 226u, 10u, 0u, 0x8B94586263CA99C1ull, "Bus 2 (Wrecked)" },
    { 227u, 10u, 0u, 0x49BCB0CD2D5CEE43ull, "Coach" },
    { 228u, 10u, 0u, 0xF93024C990FA5BEEull, "Crane" },
    { 229u, 10u, 0u, 0x14A504B2366C4081ull, "Dump" },
    { 230u, 10u, 0u, 0x1E24E10BAA8F013Aull, "Forklift" },
    { 231u, 10u, 0u, 0xEF09B242B682B9A9ull, "Furrow TC2350" },
    { 232u, 10u, 0u, 0xA3BA78A119B73731ull, "Guardian TX2" },
    { 233u, 10u, 0u, 0xA2D98D0BFF75BABBull, "Hauler" },
    { 234u, 10u, 0u, 0x21D5061307A28EDCull, "Journey" },
    { 235u, 10u, 0u, 0x449A8943A9DA8B26ull, "MB 210" },
    { 236u, 10u, 0u, 0xAFB9906D03F76A66ull, "Minivan" },
    { 237u, 10u, 0u, 0x3CBD42C50F146E14ull, "Mobility Scooter" },
    { 238u, 10u, 0u, 0x2E5F37F8732E594Full, "Mule" },
    { 239u, 10u, 0u, 0xD9DFB2A33DCC6CD0ull, "Packer" },
    { 240u, 10u, 0u, 0xEFA16C1FC306C197ull, "Phantom 3" },
    { 241u, 10u, 0u, 0x8FDCF2BD589C7CA0ull, "Rental Bus" },
    { 242u, 10u, 0u, 0x61E7A0A5901B7F5Cull, "Ripley" },
    { 243u, 10u, 0u, 0xA8E5B3B75595F855ull, "Rubble" },
    { 244u, 10u, 0u, 0xF1F7FF01F23FE089ull, "Rumpo" },
    { 245u, 10u, 0u, 0xFBE64412FD712CE6ull, "Speedo" },
    { 246u, 10u, 0u, 0xCECE28CC3ED61D3Eull, "Spritz" },
    { 247u, 10u, 0u, 0x17CBD2686317A450ull, "Taco" },
    { 248u, 10u, 0u, 0xE335F1738A073FEBull, "Telehandler" },
    { 249u, 10u, 0u, 0x81641535832FBD74ull, "Tip Truck" },
    { 250u, 10u, 0u, 0x3F0D910B190DB6FCull, "Tow Truck" },
    { 251u, 10u, 0u, 0x384976E3228FB145ull, "Tractor 2" },
    { 252u, 10u, 0u, 0x7F6580222551992Eull, "Wheelchair" },
    { 253u, 10u, 0u, 0x9694FFEC76339500ull, "Youga 2" },
    { 254u, 10u, 0u, 0x96E180FBD7265F71ull, "Youga XL" },
};

int vehicle_cat_count(void)
{
    return VEHICLE_CAT_COUNT;
}

const char *vehicle_cat_name(int cat)
{
    if (cat < 0 || cat >= VEHICLE_CAT_COUNT)
        return "Vehicles";
    return kVehicleCats[cat].name;
}

int vehicle_cat_item_count(int cat)
{
    if (cat < 0 || cat >= VEHICLE_CAT_COUNT)
        return 0;
    return (int)kVehicleCats[cat].count;
}

const VehicleEntry *vehicle_cat_item(int cat, int index)
{
    if (cat < 0 || cat >= VEHICLE_CAT_COUNT || index < 0)
        return NULL;
    if (index >= (int)kVehicleCats[cat].count)
        return NULL;
    return &kVehicles[kVehicleCats[cat].offset + (uint16_t)index];
}

const VehicleEntry *vehicle_by_id(uint16_t veh_id)
{
    if (veh_id == VEHICLE_ID_NONE || veh_id > VEHICLE_TOTAL_COUNT)
        return NULL;
    return &kVehicles[veh_id - 1u];
}

bool vehicle_is_aircraft(uint16_t veh_id)
{
    const VehicleEntry *v = vehicle_by_id(veh_id);
    return v && v->is_aircraft != 0u;
}
