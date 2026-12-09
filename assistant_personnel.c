/*
 * ASSISTANT PERSONNEL - gestion de taches et de rendez-vous (langage C)
 *
 * Structures de donnees avancees utilisees :
 *   1. Liste chainee TRIEE  : l'agenda, classe par date/heure (puis priorite).
 *   2. PILE                 : historique des operations (annulation de la derniere).
 *   3. FILE                 : rappels des prochaines echeances (la plus proche d'abord).
 *
 * Modules obligatoires : taches/rendez-vous, informations de planification,
 * consultation par periode, modification/suppression, suivi d'avancement,
 * detection des retards et des conflits.
 * Modules complementaires : rappels, recherche par mot-cle (+ sauvegarde fichier),
 * reinitialisation de l'agenda (option 14), suppression de la demo (option 13).
 *
 * Fichiers de donnees :
 *   agenda.txt : sauvegarde implicite (lu au demarrage, reecrit apres chaque operation)
 *   demo.txt   : jeu de test explicite, charge uniquement par l'option 12 (fusion sans doublons)
 *
 * Controles : saisies validees, doublons refuses, operations incoherentes refusees,
 * allocations verifiees, toute la memoire liberee a la sortie.
 *
 * Compilation : gcc -Wall -Wextra -std=c99 -o assistant assistant.c
 * Utilisation : ./assistant            (fichier par defaut : agenda.txt)
 *               ./assistant fichier.txt (fichier de donnees au choix)
 * (les messages sont volontairement sans accents pour s'afficher
 *  correctement dans toutes les consoles, y compris Windows)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <time.h>

#define TITRE_MAX       64
#define DESC_MAX        128
#define FICHIER_DEFAUT  "agenda.txt"   /* sauvegarde automatique (lu au demarrage, ecrit en continu) */
#define FICHIER_DEMO    "demo.txt"     /* jeu de test, lu uniquement par l'option 12 du menu */
#define MAX_HISTORIQUE  50      /* taille maximale de la pile d'annulation */

/* ------------------------------------------------------------------ */
/*  Types                                                              */
/* ------------------------------------------------------------------ */
typedef enum { TACHE = 0, RDV = 1 } TypeActivite;
typedef enum { A_FAIRE = 0, EN_COURS = 1, TERMINE = 2, ANNULE = 3 } Etat;

typedef struct Activite {
    int id;
    TypeActivite type;
    char titre[TITRE_MAX];
    char desc[DESC_MAX];
    int annee, mois, jour;
    int heure, minute;
    int duree;              /* en minutes (0 = ponctuelle) */
    int priorite;           /* 1 = haute, 2 = moyenne, 3 = basse */
    Etat etat;
    int demo;               /* 1 = ajoutee par le chargement de la demo (option 12) */
    struct Activite *suivant;
} Activite;

/* --- Pile : historique des operations --- */
typedef enum { OP_AJOUT, OP_SUPPR, OP_MODIF, OP_ETAT } TypeOp;
typedef struct Op {
    TypeOp type;
    int id;                 /* activite concernee */
    Activite avant;         /* copie de l'activite AVANT l'operation */
    struct Op *suivant;
} Op;

/* --- File : rappels --- */
typedef struct NoeudFile {
    Activite a;             /* copie de l'activite */
    struct NoeudFile *suivant;
} NoeudFile;
typedef struct { NoeudFile *tete, *queue; int taille; } File;

static const char *LIB_ETAT[] = { "A faire", "En cours", "Termine", "Annule" };
static const char *LIB_PRIO[] = { "", "Haute", "Moyenne", "Basse" };
static const char *LIB_TYPE[] = { "Tache", "RDV" };

/* ------------------------------------------------------------------ */
/*  Variables globales                                                 */
/* ------------------------------------------------------------------ */
static Activite *agenda = NULL;     /* liste chainee triee */
static Op *pile = NULL;             /* sommet de la pile   */
static int taille_pile = 0;
static File rappels = { NULL, NULL, 0 };
static int prochain_id = 1;
static int eof_atteint = 0;
static const char *fichier = FICHIER_DEFAUT;   /* modifiable : ./assistant autre.txt */

static const char *MSG_MEMOIRE = "Erreur : memoire insuffisante, operation annulee.";

/* ------------------------------------------------------------------ */
/*  Dates et heures                                                    */
/* ------------------------------------------------------------------ */
static int est_bissextile(int a) { return (a % 4 == 0 && a % 100 != 0) || a % 400 == 0; }

static int jours_dans_mois(int m, int a) {
    static const int t[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return (m == 2 && est_bissextile(a)) ? 29 : t[m - 1];
}

static int date_valide(int j, int m, int a) {
    return a >= 1970 && a <= 2200 && m >= 1 && m <= 12 && j >= 1 && j <= jours_dans_mois(m, a);
}

/* nombre de jours depuis le 01/01/1970 */
static long jours_depuis_epoque(int y, int m, int d) {
    y -= (m <= 2);
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void date_de_jours(long z, int *y, int *m, int *d) {
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long yy = yoe + era * 400;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

/* cle de tri : minutes depuis le 01/01/1970 00:00 */
static long cle_de(int a, int m, int j, int h, int mi) {
    return jours_depuis_epoque(a, m, j) * 1440L + h * 60 + mi;
}
static long cle(const Activite *a) { return cle_de(a->annee, a->mois, a->jour, a->heure, a->minute); }
static long fin_reelle(const Activite *a) { return cle(a) + a->duree; }
static long fin_conflit(const Activite *a) { return cle(a) + (a->duree > 0 ? a->duree : 1); }

/* instant present (horloge de l'ordinateur) */
static long maintenant(void) {
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    if (!lt) return 0;
    return cle_de(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour, lt->tm_min);
}

static void texte_cle(long k, char *out, size_t n) {
    int y, m, d;
    long j = k / 1440, r = k % 1440;
    date_de_jours(j, &y, &m, &d);
    snprintf(out, n, "%02d/%02d/%04d %02d:%02d", d, m, y, (int)(r / 60), (int)(r % 60));
}

static void date_du_jour(int *j, int *m, int *a) { date_de_jours(maintenant() / 1440, a, m, j); }

/* ------------------------------------------------------------------ */
/*  Saisie controlee                                                   */
/* ------------------------------------------------------------------ */
static void nettoyer(char *s) {          /* supprime les espaces en debut et fin */
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static int lire_ligne(const char *invite, char *buf, size_t n) {
    printf("%s", invite);
    fflush(stdout);
    if (!fgets(buf, (int)n, stdin)) { buf[0] = 0; eof_atteint = 1; return 0; }
    size_t len = strlen(buf);
    if (len == n - 1 && buf[len - 1] != '\n') {      /* ligne trop longue : on jette le reste */
        int c;
        while ((c = getchar()) != '\n' && c != EOF) { }
    }
    buf[strcspn(buf, "\r\n")] = 0;
    nettoyer(buf);
    return 1;
}

static int confirmer(const char *question) {
    char rep[32];
    for (;;) {
        if (!lire_ligne(question, rep, sizeof rep)) return 0;
        if (!strcmp(rep, "o") || !strcmp(rep, "O") || !strcmp(rep, "oui") || !strcmp(rep, "OUI")) return 1;
        if (!strcmp(rep, "n") || !strcmp(rep, "N") || !strcmp(rep, "non") || !strcmp(rep, "NON")) return 0;
        puts("Repondez par o (oui) ou n (non).");
    }
}

/* Entree vide = on garde la valeur courante *val */
static int saisir_entier(const char *inv, int min, int max, int *val) {
    char buf[64], msg[200];
    snprintf(msg, sizeof msg, "%s [%d] : ", inv, *val);
    for (;;) {
        if (!lire_ligne(msg, buf, sizeof buf)) return 0;
        if (buf[0] == 0) return 1;
        char *fin;
        long v = strtol(buf, &fin, 10);
        if (fin != buf && *fin == 0 && v >= min && v <= max) { *val = (int)v; return 1; }
        printf("Valeur invalide (attendu : nombre entier de %d a %d).\n", min, max);
    }
}

static int saisir_date(const char *inv, int *j, int *m, int *a) {
    char buf[64], msg[200];
    snprintf(msg, sizeof msg, "%s (JJ/MM/AAAA) [%02d/%02d/%04d] : ", inv, *j, *m, *a);
    for (;;) {
        if (!lire_ligne(msg, buf, sizeof buf)) return 0;
        if (buf[0] == 0) return 1;
        int jj, mm, aa, pos = 0;
        if (sscanf(buf, "%d/%d/%d%n", &jj, &mm, &aa, &pos) == 3 && buf[pos] == 0 &&
            date_valide(jj, mm, aa)) {
            *j = jj; *m = mm; *a = aa; return 1;
        }
        puts("Date invalide (format JJ/MM/AAAA, date reelle entre 1970 et 2200).");
    }
}

static int saisir_heure(const char *inv, int *h, int *mi) {
    char buf[64], msg[200];
    snprintf(msg, sizeof msg, "%s (HH:MM) [%02d:%02d] : ", inv, *h, *mi);
    for (;;) {
        if (!lire_ligne(msg, buf, sizeof buf)) return 0;
        if (buf[0] == 0) return 1;
        int hh, mm, pos = 0;
        if (sscanf(buf, "%d:%d%n", &hh, &mm, &pos) == 2 && buf[pos] == 0 && hh >= 0 && hh < 24 &&
            mm >= 0 && mm < 60) {
            *h = hh; *mi = mm; return 1;
        }
        puts("Heure invalide (format HH:MM, de 00:00 a 23:59).");
    }
}

static int saisir_texte(const char *inv, char *dest, size_t taille, int obligatoire) {
    char buf[256], msg[300];
    for (;;) {
        if (dest[0]) snprintf(msg, sizeof msg, "%s [%.60s] : ", inv, dest);
        else snprintf(msg, sizeof msg, "%s : ", inv);
        if (!lire_ligne(msg, buf, sizeof buf)) return 0;
        if (buf[0] == 0) {
            if (dest[0] || !obligatoire) return 1;
            puts("Ce champ est obligatoire.");
            continue;
        }
        if (!obligatoire && !strcmp(buf, "-")) { dest[0] = 0; return 1; }
        if (strlen(buf) >= taille) {
            printf("Texte trop long (maximum %d caracteres).\n", (int)taille - 1);
            continue;
        }
        for (char *p = buf; *p; p++) if (*p == '|') *p = '/';   /* '|' = separateur du fichier */
        strcpy(dest, buf);
        return 1;
    }
}

/* Identifiant : Entree = annuler (renvoie 0) */
static int saisir_id(const char *inv) {
    char buf[64];
    for (;;) {
        if (!lire_ligne(inv, buf, sizeof buf)) return 0;
        if (buf[0] == 0) return 0;
        char *fin;
        long v = strtol(buf, &fin, 10);
        if (fin != buf && *fin == 0 && v >= 1 && v <= 1000000000L) return (int)v;
        puts("Identifiant invalide (nombre entier positif attendu).");
    }
}

static int contient_ci(const char *texte, const char *motif) {
    size_t n = strlen(texte), m = strlen(motif);
    if (m == 0) return 1;
    for (size_t i = 0; i + m <= n; i++) {
        size_t k = 0;
        while (k < m && tolower((unsigned char)texte[i + k]) == tolower((unsigned char)motif[k])) k++;
        if (k == m) return 1;
    }
    return 0;
}

static int memes_textes_ci(const char *a, const char *b) {
    return strlen(a) == strlen(b) && contient_ci(a, b);
}

/* ------------------------------------------------------------------ */
/*  Predicats metier                                                   */
/* ------------------------------------------------------------------ */
static int actif(const Activite *a) { return a->etat == A_FAIRE || a->etat == EN_COURS; }
static int en_retard(const Activite *a, long now) { return actif(a) && fin_reelle(a) < now; }
static int chevauche(const Activite *a, const Activite *b) {
    return cle(a) < fin_conflit(b) && cle(b) < fin_conflit(a);
}

/* ------------------------------------------------------------------ */
/*  STRUCTURE 1 : liste chainee triee (agenda)                         */
/* ------------------------------------------------------------------ */
/* a avant b ? : date/heure, puis priorite (haute d'abord), puis id */
static int avant(const Activite *a, const Activite *b) {
    long ka = cle(a), kb = cle(b);
    if (ka != kb) return ka < kb;
    if (a->priorite != b->priorite) return a->priorite < b->priorite;
    return a->id < b->id;
}

/* relie un noeud deja alloue a sa place dans la liste (aucune allocation) */
static void rattacher(Activite *n) {
    n->suivant = NULL;
    if (!agenda || avant(n, agenda)) { n->suivant = agenda; agenda = n; return; }
    Activite *p = agenda;
    while (p->suivant && !avant(n, p->suivant)) p = p->suivant;
    n->suivant = p->suivant;
    p->suivant = n;
}

/* sort un noeud de la liste SANS le liberer (renvoie NULL s'il n'existe pas) */
static Activite *detacher(int id) {
    Activite *prec = NULL, *p = agenda;
    while (p && p->id != id) { prec = p; p = p->suivant; }
    if (!p) return NULL;
    if (prec) prec->suivant = p->suivant; else agenda = p->suivant;
    p->suivant = NULL;
    return p;
}

/* copie src dans un nouveau noeud ; NULL si l'allocation echoue */
static Activite *inserer_trie(const Activite *src) {
    Activite *n = malloc(sizeof *n);
    if (!n) return NULL;
    *n = *src;
    rattacher(n);
    return n;
}

static int retirer(int id) {             /* detache puis libere */
    Activite *n = detacher(id);
    if (!n) return 0;
    free(n);
    return 1;
}

static Activite *chercher(int id) {
    for (Activite *p = agenda; p; p = p->suivant) if (p->id == id) return p;
    return NULL;
}

static void liberer_agenda(void) {
    while (agenda) { Activite *t = agenda; agenda = agenda->suivant; free(t); }
}

/* doublon : meme type, meme titre (sans tenir compte de la casse), meme date et heure */
static Activite *trouver_doublon(const Activite *a, int ignorer_id) {
    long k = cle(a);
    for (Activite *p = agenda; p; p = p->suivant) {
        if (cle(p) > k) break;                       /* liste triee */
        if (p->id != ignorer_id && p->type == a->type && cle(p) == k &&
            memes_textes_ci(p->titre, a->titre))
            return p;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/*  STRUCTURE 2 : pile (historique / annulation)                       */
/* ------------------------------------------------------------------ */
static int empiler(TypeOp type, int id, const Activite *avant_op) {
    Op *o = malloc(sizeof *o);
    if (!o) return 0;
    memset(&o->avant, 0, sizeof o->avant);
    o->type = type;
    o->id = id;
    if (avant_op) o->avant = *avant_op;
    o->avant.suivant = NULL;
    o->suivant = pile;
    pile = o;
    taille_pile++;
    if (taille_pile > MAX_HISTORIQUE) {              /* on oublie l'operation la plus ancienne */
        Op *p = pile;
        while (p->suivant && p->suivant->suivant) p = p->suivant;
        free(p->suivant);
        p->suivant = NULL;
        taille_pile--;
    }
    return 1;
}

static int depiler(void) {                           /* retire et libere le sommet */
    if (!pile) return 0;
    Op *t = pile;
    pile = t->suivant;
    free(t);
    taille_pile--;
    return 1;
}

static void vider_pile(void) { while (depiler()) { } }

/* ------------------------------------------------------------------ */
/*  STRUCTURE 3 : file (rappels)                                       */
/* ------------------------------------------------------------------ */
static int enfiler(File *f, const Activite *a) {
    NoeudFile *n = malloc(sizeof *n);
    if (!n) return 0;
    n->a = *a;
    n->a.suivant = NULL;
    n->suivant = NULL;
    if (f->queue) f->queue->suivant = n; else f->tete = n;
    f->queue = n;
    f->taille++;
    return 1;
}

static int defiler(File *f, Activite *out) {
    if (!f->tete) return 0;
    NoeudFile *t = f->tete;
    *out = t->a;
    f->tete = t->suivant;
    if (!f->tete) f->queue = NULL;
    f->taille--;
    free(t);
    return 1;
}

static void vider_file(File *f) { Activite a; while (defiler(f, &a)) { } }

/* La file est remplie dans l'ordre de l'agenda trie : le plus proche sort en premier */
static int reconstruire_rappels(void) {
    long now = maintenant();
    vider_file(&rappels);
    for (Activite *p = agenda; p; p = p->suivant)
        if (actif(p) && cle(p) >= now && !enfiler(&rappels, p)) {
            vider_file(&rappels);
            return 0;
        }
    return 1;
}

/* ------------------------------------------------------------------ */
/*  Persistance                                                        */
/* ------------------------------------------------------------------ */
static void sauvegarder(void) {
    FILE *f = fopen(fichier, "w");
    if (!f) { puts("Attention : sauvegarde impossible."); return; }
    int ok = 1;
    for (Activite *a = agenda; a; a = a->suivant)
        if (fprintf(f, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%s|%s|%d\n", a->id, a->type, a->annee, a->mois,
                    a->jour, a->heure, a->minute, a->duree, a->priorite, a->etat, a->titre,
                    a->desc, a->demo) < 0)
            ok = 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok) puts("Attention : erreur pendant la sauvegarde.");
}

/* Lit un fichier de donnees. nouveaux_id = 1 : les identifiants du fichier sont ignores et
 * de nouveaux sont attribues (fusion dans un agenda existant). Renvoie 0 si le fichier
 * n'existe pas ; sinon 1, avec le nombre de lignes ajoutees et ignorees. */
static int lire_fichier(const char *nom, int nouveaux_id, int *ajoutees, int *ignorees) {
    FILE *f = fopen(nom, "r");
    if (!f) return 0;
    char ligne[512];
    *ajoutees = 0;
    *ignorees = 0;
    while (fgets(ligne, sizeof ligne, f)) {
        Activite a;
        int t, e;
        memset(&a, 0, sizeof a);
        int pos = 0;
        sscanf(ligne, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%n", &a.id, &t, &a.annee, &a.mois, &a.jour,
               &a.heure, &a.minute, &a.duree, &a.priorite, &e, &pos);
        if (pos > 0) {                               /* fin de ligne : titre|description[|demo] */
            char *reste = ligne + pos;
            reste[strcspn(reste, "\r\n")] = 0;
            char *s1 = strchr(reste, '|');           /* '|' ne peut pas figurer dans un texte */
            char *s2 = s1 ? strchr(s1 + 1, '|') : NULL;
            snprintf(a.titre, sizeof a.titre, "%.*s", (int)(s1 ? (size_t)(s1 - reste) : strlen(reste)), reste);
            if (s1)
                snprintf(a.desc, sizeof a.desc, "%.*s", (int)(s2 ? (size_t)(s2 - (s1 + 1)) : strlen(s1 + 1)), s1 + 1);
            if (s2) a.demo = atoi(s2 + 1) == 1;      /* anciens fichiers : pas de champ = 0 */
        }
        nettoyer(a.titre);
        nettoyer(a.desc);
        if (pos == 0 || a.id < 1 || !date_valide(a.jour, a.mois, a.annee) || t < 0 || t > 1 ||
            e < 0 || e > 3 || a.heure < 0 || a.heure > 23 || a.minute < 0 || a.minute > 59 ||
            a.duree < 0 || a.duree > 1440 || a.priorite < 1 || a.priorite > 3 || !a.titre[0]) {
            (*ignorees)++;
            continue;
        }
        a.type = (TypeActivite)t;
        a.etat = (Etat)e;
        if (nouveaux_id) {
            if (trouver_doublon(&a, 0)) { (*ignorees)++; continue; }
            a.id = prochain_id;
            a.demo = 1;                              /* marque : activite venant de la demo */
        } else if (chercher(a.id) || trouver_doublon(&a, 0)) {
            (*ignorees)++;
            continue;
        }
        if (!inserer_trie(&a)) { puts(MSG_MEMOIRE); break; }
        (*ajoutees)++;
        if (nouveaux_id) prochain_id++;
        else if (a.id >= prochain_id) prochain_id = a.id + 1;
    }
    fclose(f);
    return 1;
}

/* chargement implicite au demarrage : fichier absent = agenda vide */
static void charger(void) {
    int ajoutees, ignorees;
    if (!lire_fichier(fichier, 0, &ajoutees, &ignorees)) return;
    if (ignorees > 0)
        printf("Chargement : %d ligne(s) invalide(s) ou en double ignoree(s).\n", ignorees);
}

/* ------------------------------------------------------------------ */
/*  Affichage                                                          */
/* ------------------------------------------------------------------ */
static void entete(void) {
    printf("%-4s %-6s %-10s %-5s %-7s %-8s %-9s %s\n", "ID", "Type", "Date", "Heure", "Duree",
           "Priorite", "Etat", "Titre");
    puts("---------------------------------------------------------------------------");
}

static void ligne(const Activite *a, long now) {
    char duree[16];
    if (a->duree > 0) snprintf(duree, sizeof duree, "%dmin", a->duree); else strcpy(duree, "-");
    printf("%-4d %-6s %02d/%02d/%04d %02d:%02d %-7s %-8s %-9s %s%s\n", a->id, LIB_TYPE[a->type],
           a->jour, a->mois, a->annee, a->heure, a->minute, duree, LIB_PRIO[a->priorite],
           LIB_ETAT[a->etat], a->titre, en_retard(a, now) ? "  [RETARD]" : "");
}

static void detail(const Activite *a) {
    puts("");
    entete();
    ligne(a, maintenant());
    if (a->desc[0]) printf("Description : %s\n", a->desc);
}

static void duree_relative(long minutes, char *out, size_t n) {
    if (minutes < 60) snprintf(out, n, "%ld min", minutes);
    else if (minutes < 1440) snprintf(out, n, "%ldh%02ld", minutes / 60, minutes % 60);
    else snprintf(out, n, "%ld j %ldh", minutes / 1440, (minutes % 1440) / 60);
}

/* ------------------------------------------------------------------ */
/*  Conflits et retards                                                */
/* ------------------------------------------------------------------ */
/* affiche les conflits d'une activite donnee (meme pas encore inseree), renvoie leur nombre */
static int signaler_conflits_de(const Activite *a) {
    int n = 0;
    if (!actif(a)) return 0;
    for (Activite *p = agenda; p; p = p->suivant) {
        if (p->id == a->id || !actif(p)) continue;
        if (chevauche(a, p)) {
            if (n == 0) puts("  /!\\ CONFLIT de planification avec :");
            printf("      #%d %s (%02d/%02d/%04d %02d:%02d, %d min)\n", p->id, p->titre, p->jour,
                   p->mois, p->annee, p->heure, p->minute, p->duree);
            n++;
        }
    }
    return n;
}

static int lister_retards(int verbeux) {
    long now = maintenant();
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant)
        if (en_retard(p, now)) {
            if (verbeux) {
                if (n == 0) { puts("\n--- Activites en retard ---"); entete(); }
                ligne(p, now);
            }
            n++;
        }
    if (verbeux && n == 0) puts("\nAucune activite en retard.");
    return n;
}

static int lister_conflits(int verbeux) {
    int n = 0;
    if (verbeux) puts("\n--- Conflits de planification ---");
    for (Activite *p = agenda; p; p = p->suivant) {
        if (!actif(p)) continue;
        for (Activite *q = p->suivant; q; q = q->suivant) {
            if (cle(q) >= fin_conflit(p)) break;        /* liste triee : inutile d'aller plus loin */
            if (actif(q) && chevauche(p, q)) {
                if (verbeux)
                    printf("#%d \"%s\" (%02d:%02d, %d min)  <-->  #%d \"%s\" (%02d/%02d %02d:%02d, %d min)\n",
                           p->id, p->titre, p->heure, p->minute, p->duree, q->id, q->titre,
                           q->jour, q->mois, q->heure, q->minute, q->duree);
                n++;
            }
        }
    }
    if (verbeux && n == 0) puts("Aucun conflit.");
    return n;
}

/* ------------------------------------------------------------------ */
/*  Operations sur l'agenda                                            */
/* ------------------------------------------------------------------ */
static int saisir_activite(Activite *a) {
    int type = a->type + 1, prio = a->priorite;
    if (!saisir_entier("Type (1=Tache, 2=Rendez-vous)", 1, 2, &type)) return 0;
    a->type = (TypeActivite)(type - 1);
    if (!saisir_texte("Titre", a->titre, TITRE_MAX, 1)) return 0;
    if (!saisir_texte("Description (facultatif, '-' pour effacer)", a->desc, DESC_MAX, 0)) return 0;
    if (!saisir_date("Date", &a->jour, &a->mois, &a->annee)) return 0;
    if (!saisir_heure("Heure", &a->heure, &a->minute)) return 0;
    for (;;) {
        const char *inv = a->type == RDV ? "Duree en minutes (1 a 1440)"
                                         : "Duree en minutes (0 = ponctuelle)";
        if (!saisir_entier(inv, 0, 1440, &a->duree)) return 0;
        if (a->type == RDV && a->duree < 1) {
            puts("Un rendez-vous doit durer au moins 1 minute.");
            continue;
        }
        break;
    }
    if (!saisir_entier("Priorite (1=Haute, 2=Moyenne, 3=Basse)", 1, 3, &prio)) return 0;
    a->priorite = prio;
    return 1;
}

static int memes_infos(const Activite *a, const Activite *b) {
    return a->type == b->type && !strcmp(a->titre, b->titre) && !strcmp(a->desc, b->desc) &&
           cle(a) == cle(b) && a->duree == b->duree && a->priorite == b->priorite;
}

static void ajouter(void) {
    Activite a;
    memset(&a, 0, sizeof a);
    a.type = TACHE; a.heure = 9; a.minute = 0; a.priorite = 2; a.etat = A_FAIRE;
    date_du_jour(&a.jour, &a.mois, &a.annee);
    puts("\n--- Nouvelle activite (Entree = valeur entre crochets) ---");
    if (!saisir_activite(&a)) return;
    if (cle(&a) < maintenant()) {
        puts("Refuse : la date et l'heure sont dans le passe.");
        return;
    }
    Activite *d = trouver_doublon(&a, 0);
    if (d) {
        printf("Refuse : doublon de l'activite #%d (meme type, titre, date et heure).\n", d->id);
        return;
    }
    a.id = prochain_id;
    if (signaler_conflits_de(&a) > 0 && !confirmer("Ajouter malgre ce conflit (o/n) ? ")) {
        puts("Ajout abandonne.");
        return;
    }
    if (!inserer_trie(&a)) { puts(MSG_MEMOIRE); return; }
    if (!empiler(OP_AJOUT, a.id, NULL)) {
        retirer(a.id);
        puts(MSG_MEMOIRE);
        return;
    }
    prochain_id++;
    sauvegarder();
    printf("Activite #%d ajoutee.\n", a.id);
}

static void modifier(void) {
    if (!agenda) { puts("L'agenda est vide : aucune activite a modifier."); return; }
    int id = saisir_id("ID de l'activite a modifier (Entree = annuler) : ");
    if (!id) return;
    Activite *p = chercher(id);
    if (!p) { puts("Activite introuvable."); return; }
    if (!actif(p)) {
        puts("Refuse : une activite terminee ou annulee ne peut pas etre modifiee.");
        puts("Rouvrez-la d'abord avec l'option 5 (etat 'A faire').");
        return;
    }
    Activite ancienne = *p, nouvelle = *p;
    ancienne.suivant = NULL;
    nouvelle.suivant = NULL;
    detail(p);
    puts("\n(Entree = garder la valeur entre crochets)");
    if (!saisir_activite(&nouvelle)) return;
    if (memes_infos(&ancienne, &nouvelle)) { puts("Aucune modification."); return; }
    if (cle(&nouvelle) != cle(&ancienne) && cle(&nouvelle) < maintenant()) {
        puts("Refuse : la nouvelle date et heure sont dans le passe.");
        return;
    }
    Activite *d = trouver_doublon(&nouvelle, id);
    if (d) {
        printf("Refuse : cela ferait un doublon de l'activite #%d.\n", d->id);
        return;
    }
    if (signaler_conflits_de(&nouvelle) > 0 && !confirmer("Modifier malgre ce conflit (o/n) ? ")) {
        puts("Modification abandonnee.");
        return;
    }
    if (!empiler(OP_MODIF, id, &ancienne)) { puts(MSG_MEMOIRE); return; }
    Activite *n = detacher(id);                      /* modification en place : aucune allocation */
    *n = nouvelle;
    rattacher(n);
    sauvegarder();
    printf("Activite #%d modifiee.\n", id);
}

static void supprimer(void) {
    if (!agenda) { puts("L'agenda est vide : aucune activite a supprimer."); return; }
    int id = saisir_id("ID de l'activite a supprimer (Entree = annuler) : ");
    if (!id) return;
    Activite *p = chercher(id);
    if (!p) { puts("Activite introuvable."); return; }
    detail(p);
    if (!confirmer("Confirmer la suppression (o/n) ? ")) { puts("Suppression abandonnee."); return; }
    Activite copie = *p;
    copie.suivant = NULL;
    if (!empiler(OP_SUPPR, id, &copie)) { puts(MSG_MEMOIRE); return; }
    retirer(id);
    sauvegarder();
    puts("Activite supprimee (annulable avec l'option 11).");
}

static void changer_etat(void) {
    if (!agenda) { puts("L'agenda est vide : aucune activite a suivre."); return; }
    int id = saisir_id("ID de l'activite (Entree = annuler) : ");
    if (!id) return;
    Activite *p = chercher(id);
    if (!p) { puts("Activite introuvable."); return; }
    detail(p);
    int e = p->etat + 1;
    if (!saisir_entier("Nouvel etat (1=A faire, 2=En cours, 3=Termine, 4=Annule)", 1, 4, &e)) return;
    Etat ne = (Etat)(e - 1);
    if (ne == p->etat) { puts("Etat inchange."); return; }
    if (!actif(p) && ne != A_FAIRE) {
        puts("Refuse : une activite terminee ou annulee ne peut etre que rouverte (etat 'A faire').");
        return;
    }
    if (p->type == RDV && (ne == EN_COURS || ne == TERMINE) && cle(p) > maintenant()) {
        puts("Refuse : un rendez-vous ne peut pas etre en cours ou termine avant son heure de debut.");
        return;
    }
    Activite avant_op = *p;
    avant_op.suivant = NULL;
    if (!empiler(OP_ETAT, id, &avant_op)) { puts(MSG_MEMOIRE); return; }
    p->etat = ne;
    sauvegarder();
    printf("Activite #%d : etat -> %s.\n", id, LIB_ETAT[p->etat]);
    signaler_conflits_de(p);
}

static void annuler_derniere(void) {
    Op *op = pile;                                   /* on regarde le sommet sans le retirer */
    if (!op) { puts("Historique vide : rien a annuler."); return; }
    switch (op->type) {
    case OP_AJOUT:
        retirer(op->id);
        printf("Annule : ajout de #%d (activite supprimee).\n", op->id);
        break;
    case OP_SUPPR: {
        if (chercher(op->id) || trouver_doublon(&op->avant, op->id)) {
            puts("Annulation impossible : elle creerait un doublon.");
            return;                                  /* l'operation reste dans la pile */
        }
        if (!inserer_trie(&op->avant)) { puts(MSG_MEMOIRE); return; }
        printf("Annule : suppression de #%d (activite restauree).\n", op->id);
        break;
    }
    case OP_MODIF:
    case OP_ETAT: {
        if (trouver_doublon(&op->avant, op->id)) {
            puts("Annulation impossible : elle creerait un doublon.");
            return;
        }
        Activite *n = detacher(op->id);
        if (n) {                                     /* restauration en place : aucune allocation */
            *n = op->avant;
            rattacher(n);
        }
        if (op->type == OP_MODIF)
            printf("Annule : modification de #%d (ancienne version restauree).\n", op->id);
        else
            printf("Annule : changement d'etat de #%d (etat : %s).\n", op->id, LIB_ETAT[op->avant.etat]);
        break;
    }
    }
    depiler();
    sauvegarder();
}

/* ------------------------------------------------------------------ */
/*  Consultation par periode                                           */
/* ------------------------------------------------------------------ */
static void afficher_periode(const char *titre, long debut, long fin) {   /* [debut, fin[ */
    long now = maintenant();
    int n = 0;
    printf("\n--- %s ---\n", titre);
    for (Activite *p = agenda; p; p = p->suivant) {
        long k = cle(p);
        if (k >= fin) break;
        if (k < debut) continue;
        if (n == 0) entete();
        ligne(p, now);
        n++;
    }
    if (n == 0) puts("Aucune activite sur cette periode.");
    else printf("%d activite(s).\n", n);
}

static void consulter(void) {
    puts("\nConsulter :");
    puts("  1. Aujourd'hui");
    puts("  2. Les 7 prochains jours");
    puts("  3. Un mois");
    puts("  4. Un jour precis");
    puts("  5. Un intervalle de dates");
    puts("  6. Tout l'agenda");
    int c = 1, j, m, a;
    if (!saisir_entier("Choix", 1, 6, &c)) return;
    date_du_jour(&j, &m, &a);
    long auj = jours_depuis_epoque(a, m, j);
    char t[96];
    switch (c) {
    case 1:
        afficher_periode("Aujourd'hui", auj * 1440, (auj + 1) * 1440);
        break;
    case 2:
        afficher_periode("7 prochains jours", auj * 1440, (auj + 7) * 1440);
        break;
    case 3: {
        int mm = m, aa = a;
        if (!saisir_entier("Mois (1-12)", 1, 12, &mm)) return;
        if (!saisir_entier("Annee", 1970, 2199, &aa)) return;
        int mm2 = mm == 12 ? 1 : mm + 1, aa2 = mm == 12 ? aa + 1 : aa;
        snprintf(t, sizeof t, "Mois %02d/%04d", mm, aa);
        afficher_periode(t, jours_depuis_epoque(aa, mm, 1) * 1440, jours_depuis_epoque(aa2, mm2, 1) * 1440);
        break;
    }
    case 4:
        if (!saisir_date("Jour", &j, &m, &a)) return;
        snprintf(t, sizeof t, "Journee du %02d/%02d/%04d", j, m, a);
        afficher_periode(t, jours_depuis_epoque(a, m, j) * 1440, (jours_depuis_epoque(a, m, j) + 1) * 1440);
        break;
    case 5: {
        if (!saisir_date("Date de debut", &j, &m, &a)) return;
        int j2 = j, m2 = m, a2 = a;
        if (!saisir_date("Date de fin (incluse)", &j2, &m2, &a2)) return;
        long d1 = jours_depuis_epoque(a, m, j), d2 = jours_depuis_epoque(a2, m2, j2);
        if (d2 < d1) { puts("Refuse : la date de fin precede la date de debut."); return; }
        snprintf(t, sizeof t, "Du %02d/%02d/%04d au %02d/%02d/%04d", j, m, a, j2, m2, a2);
        afficher_periode(t, d1 * 1440, (d2 + 1) * 1440);
        break;
    }
    default:
        afficher_periode("Tout l'agenda", LONG_MIN, LONG_MAX);   /* valable meme si long = 32 bits */
    }
}

/* ------------------------------------------------------------------ */
/*  Avancement, rappels, recherche                                     */
/* ------------------------------------------------------------------ */
static void avancement(void) {
    int cpt[4] = { 0, 0, 0, 0 }, total = 0, taches = 0, rdvs = 0;
    for (Activite *p = agenda; p; p = p->suivant) {
        cpt[p->etat]++; total++;
        if (p->type == TACHE) taches++; else rdvs++;
    }
    puts("\n--- Suivi de l'avancement ---");
    printf("Total : %d activite(s) (%d tache(s), %d rendez-vous)\n", total, taches, rdvs);
    for (int i = 0; i < 4; i++) printf("  %-9s : %d\n", LIB_ETAT[i], cpt[i]);
    int utiles = total - cpt[ANNULE];
    if (utiles > 0) printf("Taux d'avancement : %d%% (%d termine(s) sur %d non annulee(s))\n",
                           cpt[TERMINE] * 100 / utiles, cpt[TERMINE], utiles);
    printf("En retard : %d | Conflits : %d\n", lister_retards(0), lister_conflits(0));
    if (cpt[TERMINE] + cpt[ANNULE] > 0) {
        puts("\nActivites terminees ou annulees :");
        long now = maintenant();
        entete();
        for (Activite *p = agenda; p; p = p->suivant)
            if (p->etat == TERMINE || p->etat == ANNULE) ligne(p, now);
    }
}

static void afficher_rappels(int horizon_h) {
    if (!reconstruire_rappels()) { puts(MSG_MEMOIRE); return; }
    long now = maintenant();
    Activite a;
    int n = 0;
    printf("\n--- Rappels : echeances dans les %d prochaine(s) heure(s) ---\n", horizon_h);
    while (rappels.tete && cle(&rappels.tete->a) - now <= horizon_h * 60L) {
        defiler(&rappels, &a);
        char dans[32];
        duree_relative(cle(&a) - now, dans, sizeof dans);
        printf("  dans %-9s -> #%d %s %s (%02d/%02d %02d:%02d, priorite %s)\n", dans, a.id,
               LIB_TYPE[a.type], a.titre, a.jour, a.mois, a.heure, a.minute, LIB_PRIO[a.priorite]);
        n++;
    }
    if (n == 0) puts("  Aucune echeance proche.");
    if (rappels.taille > 0) printf("  (%d autre(s) echeance(s) plus tard)\n", rappels.taille);
    vider_file(&rappels);
}

static void rechercher(void) {
    char mot[64];
    if (!lire_ligne("Mot-cle (titre ou description) : ", mot, sizeof mot)) return;
    if (mot[0] == 0) { puts("Mot-cle vide : recherche annulee."); return; }
    long now = maintenant();
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant)
        if (contient_ci(p->titre, mot) || contient_ci(p->desc, mot)) {
            if (n == 0) { printf("\n--- Resultats pour \"%s\" ---\n", mot); entete(); }
            ligne(p, now);
            n++;
        }
    if (n == 0) puts("Aucun resultat.");
    else printf("%d resultat(s).\n", n);
}

/* ------------------------------------------------------------------ */
/*  Jeu de demonstration (fichier demo.txt, option 12)                 */
/* ------------------------------------------------------------------ */
/* Fusion : les activites de demo.txt sont ajoutees a l'agenda courant ; les doublons sont
 * ignores et de nouveaux identifiants sont attribues. */
static void demo(void) {
    int ajoutees, ignorees;
    if (!lire_fichier(FICHIER_DEMO, 1, &ajoutees, &ignorees)) {
        printf("Fichier de demo introuvable (%s). Placez-le dans le dossier du programme.\n",
               FICHIER_DEMO);
        return;
    }
    if (ajoutees > 0) sauvegarder();
    printf("Demo : %d activite(s) ajoutee(s), %d ignoree(s) (doublon ou ligne invalide).\n",
           ajoutees, ignorees);
}

/* ------------------------------------------------------------------ */
/*  Suppression de la demo (option 14)                                 */
/* ------------------------------------------------------------------ */
/* Retire de l'historique les operations qui concernent une activite de la demo encore presente
 * (elles n'auraient plus de sens une fois l'activite supprimee). */
static void purger_pile_demo(void) {
    Op *prec = NULL, *o = pile;
    while (o) {
        Activite *p = chercher(o->id);
        Op *suiv = o->suivant;
        if (p && p->demo) {
            if (prec) prec->suivant = suiv; else pile = suiv;
            free(o);
            taille_pile--;
        } else prec = o;
        o = suiv;
    }
}

/* Supprime toutes les activites marquees "demo", meme modifiees ; les autres sont intactes. */
static void supprimer_demo(void) {
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant) if (p->demo) n++;
    if (n == 0) { puts("Aucune activite de la demo dans l'agenda."); return; }
    printf("\n%d activite(s) venant de la demo vont etre supprimees (meme modifiees).\n", n);
    puts("Vos autres activites ne sont pas touchees.");
    if (!confirmer("Confirmer la suppression de la demo (o/n) ? ")) {
        puts("Suppression abandonnee.");
        return;
    }
    purger_pile_demo();
    Activite *prec = NULL, *p = agenda;
    while (p) {
        Activite *suiv = p->suivant;
        if (p->demo) {
            if (prec) prec->suivant = suiv; else agenda = suiv;
            free(p);
        } else prec = p;
        p = suiv;
    }
    sauvegarder();
    printf("Demo supprimee : %d activite(s) retiree(s).\n", n);
}

/* ------------------------------------------------------------------ */
/*  Reinitialisation de l'agenda (option 13)                           */
/* ------------------------------------------------------------------ */
/* Supprime toutes les activites, vide l'historique et les rappels, remet les identifiants a 1
 * et reecrit le fichier de sauvegarde (vide). Confirmation obligatoire. */
static void reinitialiser(void) {
    int n = 0;
    for (Activite *p = agenda; p; p = p->suivant) n++;
    if (n == 0) { puts("L'agenda est deja vide."); return; }
    printf("\nATTENTION : les %d activite(s) vont etre supprimees definitivement.\n", n);
    puts("L'historique d'annulation sera aussi efface.");
    if (!confirmer("Confirmer la reinitialisation (o/n) ? ")) {
        puts("Reinitialisation abandonnee.");
        return;
    }
    liberer_agenda();
    vider_pile();
    vider_file(&rappels);
    prochain_id = 1;
    sauvegarder();                                   /* le fichier devient vide */
    puts("Agenda reinitialise.");
}

/* ------------------------------------------------------------------ */
/*  Menu principal                                                     */
/* ------------------------------------------------------------------ */
static void resume_demarrage(void) {
    char t[32];
    texte_cle(maintenant(), t, sizeof t);
    printf("\nNous sommes le %s.\n", t);
    int proches = 0;
    if (reconstruire_rappels()) {
        long now = maintenant();
        for (NoeudFile *n = rappels.tete; n && cle(&n->a) - now <= 1440; n = n->suivant) proches++;
        vider_file(&rappels);
    }
    printf("Resume : %d echeance(s) dans les 24 h, %d retard(s), %d conflit(s).\n", proches,
           lister_retards(0), lister_conflits(0));
}

static void menu(void) {
    char t[32];
    texte_cle(maintenant(), t, sizeof t);
    printf("\n========== ASSISTANT PERSONNEL  (%s) ==========\n", t);
    puts(" 1. Ajouter une activite        7. Retards");
    puts(" 2. Consulter (par periode)     8. Conflits de planification");
    puts(" 3. Modifier une activite       9. Rappels (prochaines echeances)");
    puts(" 4. Supprimer une activite     10. Recherche par mot-cle");
    puts(" 5. Changer l'etat (suivi)     11. Annuler la derniere operation");
    puts(" 6. Avancement / terminees     12. Charger la demo (demo.txt)");
    puts(" 0. Quitter                    13. Supprimer la demo");
    puts("                               14. Reinitialiser l'agenda");
}

/* lit un choix de menu : un nombre est obligatoire (Entree seule n'est pas un choix) */
static int lire_choix(int max) {
    char buf[64];
    for (;;) {
        if (!lire_ligne("Votre choix : ", buf, sizeof buf)) return -1;
        char *fin;
        long v = strtol(buf, &fin, 10);
        if (fin != buf && *fin == 0 && v >= 0 && v <= max) return (int)v;
        printf("Choix invalide (nombre de 0 a %d).\n", max);
    }
}

int main(int argc, char **argv) {
    if (argc > 1 && argv[1][0]) fichier = argv[1];   /* l'utilisateur choisit le fichier */
    charger();
    puts("Assistant personnel - taches et rendez-vous");
    printf("Fichier de donnees : %s\n", fichier);
    resume_demarrage();
    while (!eof_atteint) {
        menu();
        int choix = lire_choix(14);
        if (choix < 0 || choix == 0) {
            if (choix == 0) puts("Au revoir !");
            break;
        }
        switch (choix) {
        case 1: ajouter(); break;
        case 2: consulter(); break;
        case 3: modifier(); break;
        case 4: supprimer(); break;
        case 5: changer_etat(); break;
        case 6: avancement(); break;
        case 7: lister_retards(1); break;
        case 8: lister_conflits(1); break;
        case 9: {
            int h = 48;
            if (saisir_entier("Horizon en heures", 1, 8760, &h)) afficher_rappels(h);
            break;
        }
        case 10: rechercher(); break;
        case 11: annuler_derniere(); break;
        case 12: demo(); break;
        case 13: supprimer_demo(); break;
        case 14: reinitialiser(); break;
        }
    }
    sauvegarder();
    liberer_agenda();
    vider_pile();
    vider_file(&rappels);
    return 0;
}
