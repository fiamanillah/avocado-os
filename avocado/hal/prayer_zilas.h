#pragma once
#include <stdint.h>

typedef struct {
    uint8_t div;
    const char* name;
    const char* slug;
    int32_t lat_e4;
    int32_t lon_e4;
} BdZila;

#ifdef __cplusplus
inline const char* const kBdDivisions[8] = {
#else
static const char* const kBdDivisions[8] = {
#endif
    "Dhaka", "Chattogram", "Rajshahi", "Khulna",
    "Barishal", "Sylhet", "Rangpur", "Mymensingh"
};

/* All 64 districts of Bangladesh grouped by the 8 administrative divisions. */
#ifdef __cplusplus
inline const BdZila kBdZilas[64] = {
#else
static const BdZila kBdZilas[64] = {
#endif
    /* 0: Dhaka (13) */
    {0, "Dhaka",          "dhaka",          238103, 904125},
    {0, "Faridpur",       "faridpur",       236070, 898429},
    {0, "Gazipur",        "gazipur",        239999, 904203},
    {0, "Gopalganj",      "gopalganj",      230041, 898264},
    {0, "Kishoreganj",    "kishoreganj",    244449, 907766},
    {0, "Madaripur",      "madaripur",      231640, 901897},
    {0, "Manikganj",      "manikganj",      238644, 900047},
    {0, "Munshiganj",     "munshiganj",     235422, 905305},
    {0, "Narayanganj",    "narayanganj",    236336, 905056},
    {0, "Narsingdi",      "narsingdi",      239193, 907161},
    {0, "Rajbari",        "rajbari",        237574, 896444},
    {0, "Shariatpur",     "shariatpur",     232423, 903439},
    {0, "Tangail",        "tangail",        242513, 899167},
    /* 1: Chattogram (11) */
    {1, "Bandarban",      "bandarban",      221953, 922184},
    {1, "Brahmanbaria",   "brahmanbaria",   239571, 911118},
    {1, "Chandpur",       "chandpur",       232333, 906667},
    {1, "Chattogram",     "chattogram",     223569, 917832},
    {1, "Cumilla",        "cumilla",        234607, 911809},
    {1, "Cox's Bazar",    "coxs_bazar",     214272, 920058},
    {1, "Feni",           "feni",           230185, 913984},
    {1, "Khagrachhari",   "khagrachhari",   231193, 919847},
    {1, "Lakshmipur",     "lakshmipur",     229447, 908282},
    {1, "Noakhali",       "noakhali",       228697, 910997},
    {1, "Rangamati",      "rangamati",      226533, 921753},
    /* 2: Rajshahi (8) */
    {2, "Bogura",         "bogura",         248465, 893777},
    {2, "Chapainawabganj","chapainawabganj",245965, 882775},
    {2, "Joypurhat",      "joypurhat",      250968, 890227},
    {2, "Naogaon",        "naogaon",        247936, 889318},
    {2, "Natore",         "natore",         244206, 890003},
    {2, "Pabna",          "pabna",          240032, 892451},
    {2, "Rajshahi",       "rajshahi",       243745, 886042},
    {2, "Sirajganj",      "sirajganj",      244533, 897006},
    /* 3: Khulna (10) */
    {3, "Bagerhat",       "bagerhat",       226515, 897903},
    {3, "Chuadanga",      "chuadanga",      236401, 888418},
    {3, "Jashore",        "jashore",        231634, 892182},
    {3, "Jhenaidah",      "jhenaidah",      235448, 891726},
    {3, "Khulna",         "khulna",         228456, 895403},
    {3, "Kushtia",        "kushtia",        239013, 891204},
    {3, "Magura",         "magura",         234855, 894193},
    {3, "Meherpur",       "meherpur",       237622, 886318},
    {3, "Narail",         "narail",         231725, 895122},
    {3, "Satkhira",       "satkhira",       227185, 890705},
    /* 4: Barishal (6) */
    {4, "Barguna",        "barguna",        221565, 901265},
    {4, "Barishal",       "barishal",       227010, 903535},
    {4, "Bhola",          "bhola",          226854, 906482},
    {4, "Jhalokati",      "jhalokati",      226406, 902006},
    {4, "Patuakhali",     "patuakhali",     223596, 903298},
    {4, "Pirojpur",       "pirojpur",       225841, 899720},
    /* 5: Sylhet (4) */
    {5, "Habiganj",       "habiganj",       243756, 914151},
    {5, "Moulvibazar",    "moulvibazar",    244828, 917674},
    {5, "Sunamganj",      "sunamganj",      250658, 913950},
    {5, "Sylhet",         "sylhet",         248949, 918687},
    /* 6: Rangpur (8) */
    {6, "Dinajpur",       "dinajpur",       256217, 886355},
    {6, "Gaibandha",      "gaibandha",      253288, 895458},
    {6, "Kurigram",       "kurigram",       258072, 896295},
    {6, "Lalmonirhat",    "lalmonirhat",    259185, 894390},
    {6, "Nilphamari",     "nilphamari",     259318, 888560},
    {6, "Panchagarh",     "panchagarh",     263411, 885541},
    {6, "Rangpur",        "rangpur",        257439, 892752},
    {6, "Thakurgaon",     "thakurgaon",     260336, 884616},
    /* 7: Mymensingh (4) */
    {7, "Jamalpur",       "jamalpur",       249375, 899378},
    {7, "Mymensingh",     "mymensingh",     247471, 904203},
    {7, "Netrokona",      "netrokona",      248709, 907279},
    {7, "Sherpur",        "sherpur",        250205, 900153},
};
