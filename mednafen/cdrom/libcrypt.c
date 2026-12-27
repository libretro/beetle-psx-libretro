#include "libcrypt.h"

#include <string.h>

/* Only the first sector of each pair is marked. */
#define LIBCRYPT_ONE_OF_PAIR 0x01
/* Nothing is marked in the ninth minute. */
#define LIBCRYPT_NO_BACKUP   0x02
/* The program is not always named after the serial; the volume's date tells the disc too. */
#define LIBCRYPT_BY_DATE     0x04

#define LIBCRYPT_PAIR_DISTANCE 5

#define ISO_SECTOR_SIZE        2048
#define ISO_PVD_SECTOR         16
#define ISO_PVD_ROOT_LOCATION  158
#define ISO_PVD_ROOT_LENGTH    166
#define ISO_PVD_CREATED        813
#define ISO_PVD_CREATED_LENGTH 16
/* A root directory longer than this is not read to its end. */
#define ISO_MAX_ROOT_SECTORS   16

typedef struct libcrypt_entry
{
   char     serial[11];
   /* When the volume was created, where a serial has several keys. Empty for any. */
   char     created[ISO_PVD_CREATED_LENGTH + 1];
   uint16_t key;
   uint8_t  flags;
} libcrypt_entry_t;

/* From the most significant bit of the key on. */
static const uint16_t s_sectors[2][16] = {
   {14105, 14231, 14485, 14579, 14649, 14899, 15056, 15130, 15242, 15312, 15378, 15628, 15919, 16031, 16101, 16167},
   {42045, 42166, 42432, 42580, 42671, 42813, 43012, 43177, 43289, 43354, 43408, 43634, 43963, 44054, 44159, 44312}
};

/* An entry with a date is before the one of the same serial without. */
static const libcrypt_entry_t s_discs[] = {
   {"SLES-00017", "", 0xE2B8, 0}, /* Prince Naseem Boxing (Europe) (En,Fr,De,Es,It) */
   {"SCES-00311", "", 0x87AA, LIBCRYPT_ONE_OF_PAIR}, /* MediEvil (Europe) */
   {"SLES-00995", "", 0x8BB1, 0}, /* Ronaldo V-Football (Europe) (En,Fr,Nl,Sv) */
   {"SLES-01041", "", 0x6317, 0}, /* Hogs of War (Europe) */
   {"SLES-01226", "", 0x03E7, 0}, /* Actua Ice Hockey 2 (Europe) */
   {"SLES-01241", "", 0xE313, LIBCRYPT_NO_BACKUP}, /* Gekido - Urban Fighters (Europe) (En,Fr,De,Es,It) */
   {"SLES-01301", "", 0xB722, 0}, /* Legacy of Kain - Soul Reaver (Europe) */
   {"SLED-01340", "", 0xFC00, LIBCRYPT_ONE_OF_PAIR | LIBCRYPT_NO_BACKUP}, /* Net Yaroze (Europe) (Demo) */
   {"SLES-01362", "", 0x6CA6, 0}, /* Le Mans 24 Hours (Europe) (En,Fr,De,Es,It,Pt) */
   {"SCES-01431", "", 0x6547, 0}, /* Disney's Tarzan (Europe) */
   {"SCES-01444", "", 0xBD44, 0}, /* Jackie Chan Stuntmaster (Europe) */
   {"SCES-01492", "", 0xD16A, LIBCRYPT_ONE_OF_PAIR}, /* MediEvil (France) */
   {"SCES-01493", "", 0x197A, LIBCRYPT_ONE_OF_PAIR}, /* MediEvil (Germany) */
   {"SCES-01494", "", 0xAAA6, LIBCRYPT_ONE_OF_PAIR}, /* MediEvil (Italy) */
   {"SCES-01495", "", 0x0E57, LIBCRYPT_ONE_OF_PAIR}, /* MediEvil (Spain) */
   {"SCES-01516", "", 0x44F6, 0}, /* Disney Tarzan (France) */
   {"SCES-01517", "", 0xAE85, 0}, /* Disneys Tarzan (Germany) */
   {"SCES-01518", "", 0x9C27, 0}, /* Disney Tarzan (Italy) */
   {"SCES-01519", "", 0x364B, 0}, /* Disney Tarzan (Spain) */
   {"SLES-01545", "", 0xA54E, 0}, /* Michelin Rally Masters - Race of Champions (Europe) (En,De,Sv) */
   {"SCES-01564", "", 0xCEC1, 0}, /* Ape Escape (Europe) */
   {"SCES-01695", "", 0x89EA, 0}, /* Disney's Mulan - Story Studio (Europe) */
   {"SCES-01700", "1999100709000000", 0x4717, LIBCRYPT_BY_DATE}, /* This Is Football (Europe) */
   {"SCES-01701", "1999092801300000", 0xC49E, LIBCRYPT_BY_DATE}, /* Monde des Bleus, Le - Le Jeu Officiel de l'Equipe de France (France) */
   {"SCES-01702", "1999092802000000", 0x672A, LIBCRYPT_BY_DATE}, /* Fussball Live (Germany) */
   {"SCES-01703", "1999092802300000", 0x883F, LIBCRYPT_BY_DATE}, /* This Is Football (Italy) */
   {"SCES-01704", "1999092803000000", 0xCE32, LIBCRYPT_BY_DATE}, /* Esto Es Futbol (Spain) */
   {"SLES-01715", "", 0xA4F4, 0}, /* Eagle One - Harrier Attack (Europe) (En,Fr,De,Es,It) */
   {"SLES-01733", "", 0xB06D, 0}, /* UEFA Striker (Europe) (En,Fr,De,Es,It,Nl) */
   {"SCES-01763", "", 0x096F, 0}, /* Speed Freaks (Europe) */
   {"SCES-01882", "1999092803300000", 0xB364, LIBCRYPT_BY_DATE}, /* This Is Football (Europe) (Fr,Nl) */
   {"SLES-01906", "", 0x14ED, 0}, /* Mission - Impossible (Europe) (En,Fr,De,Es,It) */
   {"SLES-01907", "", 0xC0EE, 0}, /* V-Rally - Championship Edition 2 (Europe) (En,Fr,De) */
   {"SCES-01909", "", 0xE788, 0}, /* Wip3out (Europe) (En,Fr,De,Es,It) */
   {"SLES-01943", "", 0x7067, 0}, /* Radikal Bikers (Europe) (En,Fr,De,Es,It) */
   {"SCES-01979", "1999090912000000", 0x0000, 0}, /* Formula One 99 (Europe) (En,Fr,De,It) (Beta), key not known */
   {"SCES-01979", "", 0x0D9D, 0}, /* Formula One 99 (Europe) (En,Fr,De,It) */
   {"SCES-02004", "", 0xC437, 0}, /* Disney Fais Ton Histoire! Mulan (France) */
   {"SCES-02005", "", 0x9137, 0}, /* Disneys Interaktive Abenteuer - Mulan (Germany) */
   {"SCES-02006", "", 0x7554, 0}, /* Disney Libro Animato Creativo - Mulan (Italy) */
   {"SCES-02007", "", 0xE686, 0}, /* Disney's Aventura Interactiva - Mulan (Spain) */
   {"SLES-02024", "", 0x1B71, 0}, /* Legacy of Kain - Soul Reaver (France) */
   {"SLES-02025", "", 0xCA4E, 0}, /* Legacy of Kain - Soul Reaver (Germany) */
   {"SLES-02026", "", 0x116F, 0}, /* Legacy of Kain - Soul Reaver (Spain) */
   {"SLES-02027", "", 0x3A63, 0}, /* Legacy of Kain - Soul Reaver (Italy) */
   {"SCES-02028", "", 0x9AD4, 0}, /* Ape Escape (France) */
   {"SCES-02029", "", 0x26B6, 0}, /* Ape Escape (Germany) */
   {"SCES-02030", "", 0x23D9, 0}, /* Ape Escape (Italy) */
   {"SCES-02031", "", 0xD325, 0}, /* Ape Escape - La Invasion de los Monos (Spain) */
   {"SLES-02061", "", 0x8AB5, 0}, /* PGA European Tour Golf (Europe) (En,De) */
   {"SLES-02071", "", 0x2735, 0}, /* Urban Chaos (Europe) (En,Es,It) */
   {"SCES-02080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 1) */
   {"SLES-02080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 1) */
   {"SLES-02081", "", 0x6837, 0}, /* Final Fantasy VIII (France) (Disc 1) */
   {"SLES-02082", "", 0x698B, 0}, /* Final Fantasy VIII (Germany) (Disc 1) */
   {"SLES-02083", "", 0x94CD, 0}, /* Final Fantasy VIII (Italy) (Disc 1) */
   {"SLES-02084", "", 0x44BD, 0}, /* Final Fantasy VIII (Spain) (Disc 1) */
   {"SLES-02086", "", 0x16F4, 0}, /* N-Gen Racing (Europe) (En,Fr,De,Es,It) */
   {"SCES-02104", "", 0x744B, 0}, /* Spyro 2 - Gateway to Glimmer (Europe) (En,Fr,De,Es,It) */
   {"SCES-02105", "", 0xA371, 0}, /* CTR - Crash Team Racing (Europe) (En,Fr,De,Es,It,Nl) */
   {"SLES-02112", "", 0xAF44, 0}, /* SaGa Frontier 2 (Europe) */
   {"SLES-02113", "", 0x5897, 0}, /* SaGa Frontier 2 (France) */
   {"SLES-02118", "", 0x6DB0, 0}, /* SaGa Frontier 2 (Germany) */
   {"SCES-02181", "", 0x7D84, 0}, /* Disneys Tarzan (Denmark) */
   {"SCES-02182", "", 0xA8CD, 0}, /* Disneys Tarzan (Sweden) */
   {"SCES-02184", "", 0x1E5C, 0}, /* Disneyn Tarzan (Finland) */
   {"SCES-02185", "", 0x74E4, 0}, /* Disney's Tarzan (Netherlands) */
   {"SLES-02207", "", 0x3A6C, 0}, /* Dino Crisis (Europe) */
   {"SLES-02208", "", 0x71A9, 0}, /* Dino Crisis (France) */
   {"SLES-02209", "", 0x26D6, 0}, /* Dino Crisis (Germany) */
   {"SLES-02210", "", 0x632D, 0}, /* Dino Crisis (Italy) */
   {"SLES-02211", "", 0x1A57, 0}, /* Dino Crisis (Spain) */
   {"SCES-02222", "", 0xA4F8, 0}, /* Formula One 99 (Europe) (En,Es,Fi) */
   {"SCES-02264", "", 0x0E3E, 0}, /* Disney's Verhalenstudio - Mulan (Netherlands) */
   {"SCES-02269", "1999100712000000", 0x7607, LIBCRYPT_BY_DATE}, /* This Is Soccer (Australia) */
   {"SCES-02290", "", 0x12D7, 0}, /* Space Debris (Europe) */
   {"SLES-02292", "", 0x86F2, 0}, /* Premier Manager 2000 (Europe) */
   {"SLES-02293", "", 0xBA85, 0}, /* Canal+ Premier Manager (Europe) (Fr,Es,It) */
   {"SLES-02328", "", 0x3F22, 0}, /* Galerians (Europe) (Disc 1) */
   {"SLES-02329", "", 0x9D38, 0}, /* Galerians (France) (Disc 1) */
   {"SLES-02330", "", 0xE03D, 0}, /* Galerians (Germany) (Disc 1) */
   {"SLES-02354", "", 0x64E9, 0}, /* Urban Chaos (France) */
   {"SLES-02355", "", 0x4AE6, 0}, /* Urban Chaos (Germany) */
   {"SCES-02365", "", 0x1CDC, 0}, /* Barbie - Race & Ride (Europe) */
   {"SCES-02366", "", 0xD6C8, 0}, /* Barbie - Aventure Equestre (France) */
   {"SCES-02367", "", 0x96A6, 0}, /* Barbie - Race & Ride (Germany) */
   {"SCES-02368", "", 0x5C27, 0}, /* Barbie - Race & Ride (Italy) */
   {"SCES-02369", "", 0xDC25, 0}, /* Barbie - Race & Ride (Spain) */
   {"SLES-02395", "", 0xAAA9, 0}, /* Michelin Rally Masters - Race of Champions (Europe) (Fr,Es,It) */
   {"SLES-02396", "", 0xA56A, 0}, /* PGA European Tour Golf (Europe) (Fr,Es,It) */
   {"SLES-02402", "", 0xAA3A, 0}, /* Manager de Liga (Spain) (Beta) */
   {"SCES-02430", "", 0xB159, 0}, /* Space Debris (France) */
   {"SCES-02431", "", 0x7872, 0}, /* Space Debris (Germany) */
   {"SCES-02432", "", 0x13AE, 0}, /* Space Debris (Italy) */
   {"SCES-02433", "", 0xB50B, 0}, /* Space Debris (Spain) */
   {"SCES-02487", "", 0x7AD0, 0}, /* Barbie - Super Sports (Europe) */
   {"SCES-02488", "", 0x898F, 0}, /* Barbie - Sports Extreme (France) */
   {"SCES-02489", "", 0x25EA, 0}, /* Barbie - Super Sport (Germany) */
   {"SCES-02490", "", 0x0F6C, 0}, /* Barbie - Super Sports (Italy) */
   {"SCES-02491", "", 0xF01B, 0}, /* Barbie - Super Sports (Spain) */
   {"SLES-02529", "", 0xAD70, 0}, /* Resident Evil 3 - Nemesis (Europe) */
   {"SLES-02530", "", 0x7C23, 0}, /* Resident Evil 3 - Nemesis (France) */
   {"SLES-02531", "", 0xACB8, 0}, /* Resident Evil 3 - Nemesis (Germany) */
   {"SLES-02532", "", 0x1C3D, 0}, /* Resident Evil 3 - Nemesis (Spain) */
   {"SLES-02533", "", 0xEA8A, 0}, /* Resident Evil 3 - Nemesis (Italy) */
   {"SLES-02538", "", 0x6353, 0}, /* EA Sports Superbike 2000 (Europe) (En,Fr,De,Es,It,Sv) */
   {"SCES-02544", "", 0x3A17, 0}, /* MediEvil 2 (Europe) (En,Fr,De) */
   {"SCES-02545", "", 0xA96C, 0}, /* MediEvil 2 (Europe) (Es,It,Pt) */
   {"SCES-02546", "", 0x378A, 0}, /* MediEvil 2 (Russia) */
   {"SLES-02558", "", 0xD5E0, 0}, /* Parasite Eve II (Europe) (Disc 1) */
   {"SLES-02559", "", 0x5715, 0}, /* Parasite Eve II (France) (Disc 1) */
   {"SLES-02560", "", 0xDB28, 0}, /* Parasite Eve II (Germany) (Disc 1) */
   {"SLES-02561", "", 0xEA85, 0}, /* Parasite Eve II (Spain) (Disc 1) */
   {"SLES-02562", "", 0x3D94, 0}, /* Parasite Eve II (Italy) (Disc 1) */
   {"SLES-02563", "", 0x4B63, 0}, /* Anstoss - Premier Manager (Germany) */
   {"SLES-02572", "", 0x395C, 0}, /* TOCA World Touring Cars (Europe) (En,Fr,De) */
   {"SLES-02573", "", 0x5563, 0}, /* TOCA World Touring Cars (Europe) (Es,It) */
   {"SLES-02681", "", 0x1CC7, 0}, /* Ronaldo V-Football (Europe) (De,Es,It,Pt) */
   {"SLES-02688", "", 0x7368, 0}, /* Theme Park World (Europe) (En,Fr,De,Es,It,Nl,Sv) */
   {"SLES-02689", "", 0xE1D2, 0}, /* Need for Speed - Porsche 2000 (Europe) (En,De,Sv) */
   {"SLES-02698", "", 0x1C9D, 0}, /* Resident Evil 3 - Nemesis (Ireland) */
   {"SLES-02700", "", 0x27D8, 0}, /* Need for Speed - Porsche 2000 (Europe) (Fr,Es,It) */
   {"SLES-02704", "", 0x711E, 0}, /* UEFA Euro 2000 (Europe) */
   {"SLES-02705", "", 0x4AAD, 0}, /* UEFA Euro 2000 (France) */
   {"SLES-02706", "", 0x1EB1, 0}, /* UEFA Euro 2000 (Germany) */
   {"SLES-02707", "", 0xAD31, 0}, /* UEFA Euro 2000 (Italy) */
   {"SLES-02708", "", 0x5EC4, 0}, /* UEFA Euro 2000 (Spain) */
   {"SLES-02722", "", 0xB68A, 0}, /* F1 2000 (Europe) (En,Fr,De,Nl) */
   {"SLES-02723", "", 0x0FF0, 0}, /* F1 2000 (Europe) (En,Es,Sv,Da,Fi) */
   {"SLES-02724", "", 0xCE94, 0}, /* F1 2000 (Italy) */
   {"SLES-02733", "", 0xB60D, 0}, /* Walt Disney World Quest - Magical Racing Tour (Europe) (En,Fr,De,Es,It,Nl,Sv,No,Da) */
   {"SLES-02754", "", 0x1FC1, 0}, /* Vagrant Story (Europe) */
   {"SLES-02755", "", 0x5917, 0}, /* Vagrant Story (France) */
   {"SLES-02756", "", 0xE076, 0}, /* Vagrant Story (Germany) */
   {"SLES-02763", "", 0x78A6, 0}, /* SnoCross Championship Racing (Europe) (En,Fr,De,Es,It) */
   {"SLES-02766", "", 0x984F, 0}, /* Cochons de Guerre, Les (France) */
   {"SLES-02767", "", 0xAB45, 0}, /* Frontschweine (Germany) */
   {"SLES-02768", "", 0x9D68, 0}, /* Marranos en Guerra (Spain) */
   {"SLES-02769", "", 0x30DE, 0}, /* Hogs of War - Nati per Soffritto (Italy) */
   {"SLES-02824", "", 0xB385, 0}, /* RC Revenge (Europe) (En,Fr,De,Es) */
   {"SLES-02830", "", 0x62BC, 0}, /* MoHo (Europe) (En,Fr,De,Es,It) */
   {"SLES-02831", "", 0x05DE, 0}, /* TechnoMage - Die Rueckkehr der Ewigkeit (Germany) */
   {"SCES-02834", "", 0xE728, 0}, /* Crash Bash (Europe) (En,Fr,De,Es,It) */
   {"SCES-02835", "0000102410135900", 0xDD11, 0}, /* Spyro - Year of the Dragon (Europe) (En,Fr,De,Es,It) (Rev 1) */
   {"SCES-02835", "", 0x369A, 0}, /* Spyro - Year of the Dragon (Europe) (En,Fr,De,Es,It) */
   {"SLES-02839", "", 0xCB19, 0}, /* Mike Tyson Boxing (Europe) (En,Fr,De,Es,It) */
   {"SLES-02857", "", 0x5F0A, 0}, /* Sydney 2000 (Europe) */
   {"SLES-02858", "", 0x3E1A, 0}, /* Sydney 2000 (France) */
   {"SLES-02859", "", 0x255E, 0}, /* Sydney 2000 (Germany) */
   {"SLES-02860", "", 0xA792, 0}, /* Sydney 2000 (Italy) */
   {"SLES-02861", "", 0xC8DC, 0}, /* Sydney 2000 (Spain) */
   {"SLES-02862", "", 0xC3D1, 0}, /* Sydney 2000 (Australia) */
   {"SLES-02965", "", 0xB6C8, 0}, /* Final Fantasy IX (Europe) (Disc 1) */
   {"SLES-02966", "", 0xCEA1, 0}, /* Final Fantasy IX (France) (Disc 1) */
   {"SLES-02967", "", 0x725A, 0}, /* Final Fantasy IX (Germany) (Disc 1) */
   {"SLES-02968", "", 0xE516, 0}, /* Final Fantasy IX (Italy) (Disc 1) */
   {"SLES-02969", "", 0xEC61, 0}, /* Final Fantasy IX (Spain) (Disc 1) */
   {"SLES-02975", "", 0x7A91, 0}, /* LMA Manager 2001 (Europe) */
   {"SLES-02976", "", 0x6547, 0}, /* Roger Lemerre - La Selection des Champions (France) */
   {"SLES-02977", "", 0xB88D, 0}, /* BDFL Manager 2001 (Germany) */
   {"SLES-02978", "", 0x5B13, 0}, /* Football Manager Campionato 2001 (Italy) */
   {"SLES-02979", "", 0x2F4A, 0}, /* Manager de Liga 2001 (Spain) */
   {"SLES-02992", "", 0x86F2, 0}, /* Silent Bomber (Spain) */
   {"SLES-03061", "", 0x0C7E, 0}, /* F.A. Premier League Football Manager 2001, The (Europe) */
   {"SLES-03062", "", 0xB0CD, 0}, /* Fussball Manager 2001 (Germany) */
   {"SLES-03189", "", 0x4BCC, 0}, /* Disney's 102 Dalmatians - Puppies to the Rescue (Europe) (Rev 1) */
   {"SLES-03190", "", 0x710F, 0}, /* Disney's 102 Dalmatians - Puppies to the Rescue (Scandinavia) (Sv,No,Da) */
   {"SLES-03191", "", 0x6A95, 0}, /* Disney's 102 Dalmatians - Puppies to the Rescue (Europe) (Fr,De,Es,It,Nl) */
   {"SLES-03241", "", 0x7B82, 0}, /* TechnoMage - Return of Eternity (Europe) */
   {"SLES-03242", "", 0xA768, 0}, /* TechnoMage - En Quete de L'Eternite (France) */
   {"SLES-03243", "", 0x2771, 0}, /* TechnoMage - Ritorno all'Eternita (Italy) */
   {"SLES-03244", "", 0x1597, 0}, /* Technomage - El Retorno de la Eternidad (Spain) */
   {"SLES-03245", "", 0x05D7, 0}, /* TechnoMage - De Terugkeer der Eeuwigheid (Netherlands) */
   {"SLES-03324", "", 0xCD31, 0}, /* Asterix - Mega Madness (Europe) (En,Fr,De,Es,It,Nl) */
   {"SLES-03489", "", 0x90AF, 0}, /* Italian Job, The (Europe) */
   {"SLES-03519", "", 0xBB14, 0}, /* Men in Black - The Series - Crashdown (Europe) */
   {"SLES-03520", "", 0x9678, 0}, /* Men in Black - The Series - Crashdown (France) */
   {"SLES-03521", "", 0xFB20, 0}, /* Men in Black - The Series - Crashdown (Germany) */
   {"SLES-03522", "", 0xCB0E, 0}, /* Men in Black - The Series - Crashdown (Italy) */
   {"SLES-03523", "", 0x30FC, 0}, /* Men in Black - The Series - Crashdown (Spain) */
   {"SLES-03530", "", 0x93F0, 0}, /* Lucky Luke - Western Fever (Europe) (En,Fr,De,Es,It,Nl) */
   {"SLES-03603", "", 0x5AC9, 0}, /* LMA Manager 2002 (Europe) */
   {"SLES-03604", "", 0x196E, 0}, /* Roger Lemerre - La Selection des Champions 2002 (France) */
   {"SLES-03605", "", 0xF152, 0}, /* BDFL Manager 2002 (Germany) */
   {"SLES-03606", "", 0xC5D4, 0}, /* Football Manager Campionato 2002 (Italy) */
   {"SLES-03607", "", 0x8A3B, 0}, /* Manager de Liga 2002 (Spain) */
   {"SLES-03626", "", 0x4F23, 0}, /* Italian Job, The (Europe) (Fr,De,Es) */
   {"SLES-03648", "", 0x6939, 0}, /* Italian Job, The (Italy) */
   {"SCES-12080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 2) */
   {"SLES-12080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 2) */
   {"SLES-12081", "", 0x6837, 0}, /* Final Fantasy VIII (France) (Disc 2) */
   {"SLES-12082", "", 0x698B, 0}, /* Final Fantasy VIII (Germany) (Disc 2) */
   {"SLES-12083", "", 0x94CD, 0}, /* Final Fantasy VIII (Italy) (Disc 2) */
   {"SLES-12084", "", 0x44BD, 0}, /* Final Fantasy VIII (Spain) (Disc 2) */
   {"SLES-12328", "", 0x4AEC, 0}, /* Galerians (Europe) (Disc 2) */
   {"SLES-12329", "", 0x9D38, 0}, /* Galerians (France) (Disc 2) */
   {"SLES-12330", "", 0xDE03, 0}, /* Galerians (Germany) (Disc 2) */
   {"SLES-12558", "", 0xD5E0, 0}, /* Parasite Eve II (Europe) (Disc 2) */
   {"SLES-12559", "", 0x5715, 0}, /* Parasite Eve II (France) (Disc 2) */
   {"SLES-12560", "", 0xDB28, 0}, /* Parasite Eve II (Germany) (Disc 2) */
   {"SLES-12561", "", 0xEA85, 0}, /* Parasite Eve II (Spain) (Disc 2) */
   {"SLES-12562", "", 0x3D94, 0}, /* Parasite Eve II (Italy) (Disc 2) */
   {"SLES-12965", "", 0xA1D3, 0}, /* Final Fantasy IX (Europe) (Disc 2) */
   {"SLES-12966", "", 0x9731, 0}, /* Final Fantasy IX (France) (Disc 2) */
   {"SLES-12967", "", 0xD916, 0}, /* Final Fantasy IX (Germany) (Disc 2) */
   {"SLES-12968", "", 0x544F, 0}, /* Final Fantasy IX (Italy) (Disc 2) */
   {"SLES-12969", "", 0x645B, 0}, /* Final Fantasy IX (Spain) (Disc 2) */
   {"SCES-22080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 3) */
   {"SLES-22080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 3) */
   {"SLES-22081", "", 0x6837, 0}, /* Final Fantasy VIII (France) (Disc 3) */
   {"SLES-22082", "", 0x698B, 0}, /* Final Fantasy VIII (Germany) (Disc 3) */
   {"SLES-22083", "", 0x94CD, 0}, /* Final Fantasy VIII (Italy) (Disc 3) */
   {"SLES-22084", "", 0x44BD, 0}, /* Final Fantasy VIII (Spain) (Disc 3) */
   {"SLES-22328", "", 0x70D3, 0}, /* Galerians (Europe) (Disc 3) */
   {"SLES-22329", "", 0x9D38, 0}, /* Galerians (France) (Disc 3) */
   {"SLES-22330", "", 0x236B, 0}, /* Galerians (Germany) (Disc 3) */
   {"SLES-22965", "", 0x6DC2, 0}, /* Final Fantasy IX (Europe) (Disc 3) */
   {"SLES-22966", "", 0xC873, 0}, /* Final Fantasy IX (France) (Disc 3) */
   {"SLES-22967", "", 0x19B5, 0}, /* Final Fantasy IX (Germany) (Disc 3) */
   {"SLES-22968", "", 0x41CF, 0}, /* Final Fantasy IX (Italy) (Disc 3) */
   {"SLES-22969", "", 0x6636, 0}, /* Final Fantasy IX (Spain) (Disc 3) */
   {"SCES-32080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 4) */
   {"SLES-32080", "", 0x9DE0, 0}, /* Final Fantasy VIII (Europe, Australia) (Disc 4) */
   {"SLES-32081", "", 0x6837, 0}, /* Final Fantasy VIII (France) (Disc 4) */
   {"SLES-32082", "", 0x698B, 0}, /* Final Fantasy VIII (Germany) (Disc 4) */
   {"SLES-32083", "", 0x94CD, 0}, /* Final Fantasy VIII (Italy) (Disc 4) */
   {"SLES-32084", "", 0x44BD, 0}, /* Final Fantasy VIII (Spain) (Disc 4) */
   {"SLES-32965", "", 0x1EC5, 0}, /* Final Fantasy IX (Europe) (Disc 4) */
   {"SLES-32966", "", 0x35D1, 0}, /* Final Fantasy IX (France) (Disc 4) */
   {"SLES-32967", "", 0x54CD, 0}, /* Final Fantasy IX (Germany) (Disc 4) */
   {"SLES-32968", "", 0xC61D, 0}, /* Final Fantasy IX (Italy) (Disc 4) */
   {"SLES-32969", "", 0xE8C3, 0} /* Final Fantasy IX (Spain) (Disc 4) */
};

#define NUM_DISCS (sizeof(s_discs) / sizeof(s_discs[0]))

static uint32_t read_le32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static char to_upper(char c)
{
   return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* Whether the text at p, which ends at end, starts with prefix. */
static bool starts_with(const char *p, const char *end, const char *prefix)
{
   for (; *prefix; p++, prefix++)
   {
      if (p == end || to_upper(*p) != *prefix)
         return false;
   }
   return true;
}

/* SYSTEM.CNF, or its first sector when it is longer, and how much of it there is. */
static const uint8_t *find_system_cnf(libcrypt_lend_t lend, void *userdata, uint32_t root, uint32_t root_length,
      uint32_t *size)
{
   uint32_t sector;

   for (sector = 0; sector < ISO_MAX_ROOT_SECTORS && sector * ISO_SECTOR_SIZE < root_length; sector++)
   {
      const uint8_t *data = lend(userdata, root + sector);
      uint32_t       pos  = 0;

      if (!data)
         return NULL;

      /* A record does not go on in the next sector; the rest of this one is zeroes. */
      while (pos + 33 < ISO_SECTOR_SIZE && data[pos] >= 34 && pos + data[pos] <= ISO_SECTOR_SIZE)
      {
         const uint8_t *record      = data + pos;
         const char    *name        = (const char*)record + 33;
         const uint32_t name_length = record[32];

         if (name_length >= 10 && 33 + name_length <= record[0] && starts_with(name, name + name_length, "SYSTEM.CNF")
               && (name_length == 10 || name[10] == ';'))
         {
            const uint32_t location = read_le32(record + 2);
            const uint32_t length   = read_le32(record + 10);

            *size = (length < ISO_SECTOR_SIZE) ? length : ISO_SECTOR_SIZE;
            return lend(userdata, location);
         }
         pos += record[0];
      }
   }
   return NULL;
}

/* The value of the BOOT line: the program's path. */
static bool find_boot_path(const char *text, uint32_t length, const char **path, const char **path_end)
{
   const char *end = text + length;

   while (text < end)
   {
      const char *line_end = text;

      while (line_end < end && *line_end != '\r' && *line_end != '\n' && *line_end != '\0')
         line_end++;
      while (text < line_end && (*text == ' ' || *text == '\t'))
         text++;

      if (starts_with(text, line_end, "BOOT"))
      {
         text += 4;
         while (text < line_end && (*text == ' ' || *text == '\t'))
            text++;
         if (text < line_end && *text == '=')
         {
            *path     = text + 1;
            *path_end = line_end;
            return true;
         }
      }
      text = line_end + 1;
   }
   return false;
}

/* cdrom:\SLES_012.26;1 is SLES-01226. */
static bool serial_from_path(const char *path, const char *end, char *serial)
{
   const char *p;
   unsigned    length = 0;

   for (p = path; p < end; p++)
   {
      if (*p == '\\' || *p == '/' || *p == ':')
         path = p + 1;
   }

   for (p = path; p < end && *p != ';' && *p != ' ' && *p != '\t'; p++)
   {
      if (*p == '.')
         continue;
      if (length == 10)
         return false;
      serial[length++] = (*p == '_') ? '-' : to_upper(*p);
   }
   serial[length] = '\0';
   return length == 10;
}

static bool contains(const char *text, const char *end, const char *word)
{
   for (; text < end; text++)
   {
      if (starts_with(text, end, word))
         return true;
   }
   return false;
}

bool libcrypt_identify(libcrypt_lend_t lend, void *userdata, libcrypt_disc_t *disc)
{
   const uint8_t *sector   = lend(userdata, ISO_PVD_SECTOR);
   const char    *path     = NULL;
   const char    *path_end = NULL;
   uint32_t       length   = 0;
   char           created[ISO_PVD_CREATED_LENGTH];
   char           serial[11];
   unsigned       i;
   bool           by_date;

   if (!sector || sector[0] != 1 || memcmp(sector + 1, "CD001", 5) != 0)
      return false;
   memcpy(created, sector + ISO_PVD_CREATED, sizeof(created));

   sector = find_system_cnf(lend, userdata, read_le32(sector + ISO_PVD_ROOT_LOCATION),
         read_le32(sector + ISO_PVD_ROOT_LENGTH), &length);
   if (!sector || !find_boot_path((const char*)sector, length, &path, &path_end))
      return false;

   by_date = !serial_from_path(path, path_end, serial);
   if (by_date && !contains(path, path_end, "FOOTBALL"))
      return false;

   for (i = 0; i < NUM_DISCS; i++)
   {
      const libcrypt_entry_t *entry     = &s_discs[i];
      const bool              same_date = memcmp(entry->created, created, sizeof(created)) == 0;

      if (entry->flags & LIBCRYPT_BY_DATE)
      {
         if (by_date ? !same_date : strcmp(entry->serial, serial) != 0)
            continue;
      }
      else if (by_date || strcmp(entry->serial, serial) != 0 || (entry->created[0] != '\0' && !same_date))
         continue;

      disc->serial = entry->serial;
      disc->key    = entry->key;
      disc->flags  = entry->flags;
      return true;
   }
   return false;
}

unsigned libcrypt_sectors(const libcrypt_disc_t *disc, uint32_t end, uint32_t *sectors)
{
   const unsigned copies = (disc->flags & LIBCRYPT_NO_BACKUP) ? 1 : 2;
   const unsigned marked = (disc->flags & LIBCRYPT_ONE_OF_PAIR) ? 1 : 2;
   unsigned       count  = 0;
   unsigned       copy, bit, i;

   for (copy = 0; copy < copies; copy++)
   {
      for (bit = 0; bit < 16; bit++)
      {
         if (!(disc->key & (0x8000u >> bit)))
            continue;
         for (i = 0; i < marked; i++)
         {
            const uint32_t sector = (uint32_t)s_sectors[copy][bit] + i * LIBCRYPT_PAIR_DISTANCE;
            if (sector < end)
               sectors[count++] = sector;
         }
      }
   }
   return count;
}
