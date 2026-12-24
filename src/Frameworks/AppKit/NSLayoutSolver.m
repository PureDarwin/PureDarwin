// NSLayoutSolver.c - linear constraints with priorities, solved exactly
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The simplex method for layout described by Badros, Borning and Stuckey in "The Cassowary Linear
// Arithmetic Constraint Solving Algorithm" (ACM TOCHI 8(4), 2001). Each priority is a level of its own,
// so no number of low priorities outweighs a higher one.

#include "NSLayoutSolver.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define EPSILON 1e-7
// levels of priority one layout can tell apart, further ones share the lowest
#define LEVELS 24

// free variables take any value, the others are never negative, a dummy is always zero
enum { FREE, SLACK, DUMMY };

typedef struct {
    int symbol;
    double value;
} Cell;

// basic = constant + sum of the cells, which are sorted by symbol
typedef struct {
    int basic;
    double constant;
    Cell *cells;
    int count, room;
} Row;

struct PDLayoutSolver {
    unsigned char *kinds;
    int symbols, symbolRoom;
    // the row in which a symbol is basic, -1 when it is not
    int *rowOf;
    Row *rows;
    int rowCount, rowRoom;
    // what the violations of each priority add up to, one more for the helper
    Row goals[LEVELS + 1];
    float priorities[LEVELS];
    int levels;
    // reused for merging
    Cell *scratch;
    int scratchRoom;
};

static void *grow(void *block, int *room, int needed, size_t size)
{
    if (needed <= *room)
        return block;
    *room = needed * 2 + 8;
    if ((block = realloc(block, *room * size)) == NULL)
        abort();
    return block;
}

PDLayoutSolver *PDLayoutSolverCreate(void)
{
    return calloc(1, sizeof(PDLayoutSolver));
}

void PDLayoutSolverFree(PDLayoutSolver *s)
{
    for (int i = 0; i < s->rowCount; i++)
        free(s->rows[i].cells);
    for (int i = 0; i < s->levels; i++)
        free(s->goals[i].cells);
    free(s->rows);
    free(s->kinds);
    free(s->rowOf);
    free(s->scratch);
    free(s);
}

static int addSymbol(PDLayoutSolver *s, int kind)
{
    int room = s->symbolRoom;

    s->kinds = grow(s->kinds, &room, s->symbols + 1, sizeof(*s->kinds));
    s->rowOf = grow(s->rowOf, &s->symbolRoom, s->symbols + 1, sizeof(*s->rowOf));
    s->kinds[s->symbols] = kind;
    s->rowOf[s->symbols] = -1;
    return s->symbols++;
}

int PDLayoutSolverAddVariable(PDLayoutSolver *s)
{
    return addSymbol(s, FREE);
}

// where the symbol is, or belongs
static int position(const Row *row, int symbol)
{
    int low = 0, high = row->count;

    while (low < high) {
        int middle = (low + high) / 2;

        if (row->cells[middle].symbol < symbol)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

static double coefficient(const Row *row, int symbol)
{
    int at = position(row, symbol);

    return at < row->count && row->cells[at].symbol == symbol ? row->cells[at].value : 0;
}

static void removeCell(Row *row, int at)
{
    row->count--;
    memmove(row->cells + at, row->cells + at + 1, (row->count - at) * sizeof(Cell));
}

static void addCell(Row *row, int symbol, double value)
{
    int at = position(row, symbol);

    if (at < row->count && row->cells[at].symbol == symbol) {
        row->cells[at].value += value;
        if (fabs(row->cells[at].value) < EPSILON)
            removeCell(row, at);
        return;
    }
    row->cells = grow(row->cells, &row->room, row->count + 1, sizeof(Cell));
    memmove(row->cells + at + 1, row->cells + at, (row->count - at) * sizeof(Cell));
    row->cells[at] = (Cell){ symbol, value };
    row->count++;
}

// row += factor * other
static void addRow(PDLayoutSolver *s, Row *row, const Row *other, double factor)
{
    int a = 0, b = 0, n = 0;

    s->scratch = grow(s->scratch, &s->scratchRoom, row->count + other->count, sizeof(Cell));
    while (a < row->count || b < other->count) {
        Cell cell;

        if (b == other->count || (a < row->count && row->cells[a].symbol < other->cells[b].symbol))
            cell = row->cells[a++];
        else if (a == row->count || other->cells[b].symbol < row->cells[a].symbol) {
            cell = other->cells[b++];
            cell.value *= factor;
        } else {
            cell = row->cells[a++];
            cell.value += factor * other->cells[b++].value;
        }
        if (fabs(cell.value) >= EPSILON)
            s->scratch[n++] = cell;
    }
    row->cells = grow(row->cells, &row->room, n, sizeof(Cell));
    memcpy(row->cells, s->scratch, n * sizeof(Cell));
    row->count = n;
    row->constant += factor * other->constant;
}

// puts what the symbol is equal to in its place
static void substitute(PDLayoutSolver *s, Row *row, int symbol, const Row *with)
{
    int at = position(row, symbol);
    double factor;

    if (at == row->count || row->cells[at].symbol != symbol)
        return;
    factor = row->cells[at].value;
    removeCell(row, at);
    addRow(s, row, with, factor);
}

static void substituteAll(PDLayoutSolver *s, int symbol, const Row *with)
{
    for (int i = 0; i < s->rowCount; i++)
        if (&s->rows[i] != with)
            substitute(s, &s->rows[i], symbol, with);
    for (int i = 0; i < s->levels; i++)
        substitute(s, &s->goals[i], symbol, with);
}

// 0 = row becomes symbol = the rest
static void solveFor(Row *row, int symbol)
{
    int at = position(row, symbol);
    double factor = -1 / row->cells[at].value;

    removeCell(row, at);
    row->constant *= factor;
    for (int i = 0; i < row->count; i++)
        row->cells[i].value *= factor;
    row->basic = symbol;
}

static Row *newRow(PDLayoutSolver *s, Row row)
{
    s->rows = grow(s->rows, &s->rowRoom, s->rowCount + 1, sizeof(Row));
    s->rows[s->rowCount] = row;
    s->rowOf[row.basic] = s->rowCount;
    return &s->rows[s->rowCount++];
}

static void dropRow(PDLayoutSolver *s, int index)
{
    s->rowOf[s->rows[index].basic] = -1;
    free(s->rows[index].cells);
    if (index != --s->rowCount) {
        s->rows[index] = s->rows[s->rowCount];
        s->rowOf[s->rows[index].basic] = index;
    }
}

// the symbol that is zero becomes basic instead of the row's
static void pivot(PDLayoutSolver *s, int index, int entering)
{
    Row *row = &s->rows[index];
    int leaving = row->basic;

    addCell(row, leaving, -1);
    solveFor(row, entering);
    s->rowOf[leaving] = -1;
    s->rowOf[entering] = index;
    substituteAll(s, entering, row);
}

// the row that limits how far the symbol can grow
static int leavingRow(PDLayoutSolver *s, int entering)
{
    int best = -1;
    double limit = INFINITY;

    for (int i = 0; i < s->rowCount; i++) {
        double value;

        if (s->kinds[s->rows[i].basic] == FREE || (value = coefficient(&s->rows[i], entering)) >= 0)
            continue;
        value = -s->rows[i].constant / value;
        if (value < limit - EPSILON || (value < limit + EPSILON && (best < 0 || s->rows[i].basic < s->rows[best].basic))) {
            limit = fmin(limit, value);
            best = i;
        }
    }
    return best;
}

// lowers the goals in turn, a later one never at the cost of an earlier one
static void minimize(PDLayoutSolver *s, Row *goals, int levels)
{
    for (int level = 0; level < levels; level++) {
        for (int rounds = 0; rounds < 10000; rounds++) {
            int entering = -1, row;

            for (int i = 0; i < goals[level].count && entering < 0; i++) {
                Cell cell = goals[level].cells[i];
                bool costs = false;

                if (cell.value > -EPSILON || s->kinds[cell.symbol] != SLACK)
                    continue;
                for (int above = 0; above < level && !costs; above++)
                    costs = coefficient(&goals[above], cell.symbol) > EPSILON;
                if (!costs)
                    entering = cell.symbol;
            }
            if (entering < 0 || (row = leavingRow(s, entering)) < 0)
                break;
            pivot(s, row, entering);
        }
    }
}

static Row *goalFor(PDLayoutSolver *s, float priority)
{
    int at = 0;

    while (at < s->levels && s->priorities[at] > priority)
        at++;
    if (at < s->levels && s->priorities[at] == priority)
        return &s->goals[at];
    if (s->levels == LEVELS)
        return &s->goals[at < LEVELS ? at : LEVELS - 1];
    memmove(s->goals + at + 1, s->goals + at, (s->levels - at) * sizeof(Row));
    memmove(s->priorities + at + 1, s->priorities + at, (s->levels - at) * sizeof(float));
    s->levels++;
    s->priorities[at] = priority;
    s->goals[at] = (Row){ -1 };
    return &s->goals[at];
}

// a violation counts for its goal, and has no value of its own yet
static int addViolation(PDLayoutSolver *s, float priority)
{
    int symbol = addSymbol(s, SLACK);

    addCell(goalFor(s, priority), symbol, 1);
    return symbol;
}

// no symbol of the row can take it as it is: a helper does, and is then brought down to zero
static bool addWithHelper(PDLayoutSolver *s, Row row)
{
    int helper = addSymbol(s, SLACK), index;
    Row goal = { -1 };
    bool possible;

    // the goals stay up to date while the helper is worked on
    addRow(s, &goal, &row, 1);
    row.basic = helper;
    newRow(s, row);
    memmove(s->goals + 1, s->goals, s->levels * sizeof(Row));
    s->goals[0] = goal;
    s->levels++;
    minimize(s, s->goals, 1);
    possible = fabs(s->goals[0].constant) < 1e-5;
    free(s->goals[0].cells);
    memmove(s->goals, s->goals + 1, --s->levels * sizeof(Row));

    if ((index = s->rowOf[helper]) >= 0) {
        Row *last = &s->rows[index];
        int entering = -1;

        for (int i = 0; possible && i < last->count && entering < 0; i++)
            if (s->kinds[last->cells[i].symbol] == SLACK)
                entering = last->cells[i].symbol;
        if (entering >= 0)
            pivot(s, index, entering);
        else {
            // without its row the constraint is gone
            dropRow(s, index);
            return possible;
        }
    }
    for (int i = 0; i < s->rowCount; i++) {
        int at = position(&s->rows[i], helper);

        if (at < s->rows[i].count && s->rows[i].cells[at].symbol == helper)
            removeCell(&s->rows[i], at);
    }
    for (int i = 0; i < s->levels; i++) {
        int at = position(&s->goals[i], helper);

        if (at < s->goals[i].count && s->goals[i].cells[at].symbol == helper)
            removeCell(&s->goals[i], at);
    }
    s->kinds[helper] = DUMMY;
    return possible;
}

bool PDLayoutSolverAdd(PDLayoutSolver *s, const PDLayoutTerm *terms, size_t count, double constant, PDLayoutRelation relation, float priority)
{
    Row row = { -1, constant };
    int first = s->symbols, subject = -1;
    bool required = priority >= 1000;

    for (size_t i = 0; i < count; i++) {
        int in = s->rowOf[terms[i].variable];

        if (in >= 0)
            addRow(s, &row, &s->rows[in], terms[i].coefficient);
        else
            addCell(&row, terms[i].variable, terms[i].coefficient);
    }
    if (relation != PDLayoutEqual) {
        addCell(&row, addSymbol(s, SLACK), -relation);
        if (!required)
            addCell(&row, addViolation(s, priority), relation);
    } else if (!required) {
        addCell(&row, addViolation(s, priority), 1);
        addCell(&row, addViolation(s, priority), -1);
    }
    // the constant is the value the subject gets, so it cannot be negative
    if (row.constant < 0) {
        row.constant = -row.constant;
        for (int i = 0; i < row.count; i++)
            row.cells[i].value = -row.cells[i].value;
    }

    for (int i = 0; i < row.count && subject < 0; i++)
        if (s->kinds[row.cells[i].symbol] == FREE)
            subject = row.cells[i].symbol;
    for (int i = row.count - 1; i >= 0 && subject < 0; i--)
        if (row.cells[i].symbol >= first && row.cells[i].value < 0)
            subject = row.cells[i].symbol;
    if (subject < 0 && row.count == 0) {
        free(row.cells);
        return fabs(row.constant) < 1e-5;
    }
    if (subject < 0)
        return addWithHelper(s, row);
    solveFor(&row, subject);
    if (subject < first)
        substituteAll(s, subject, newRow(s, row));
    else {
        // only the goals can name a symbol this new
        const Row *with = newRow(s, row);

        for (int i = 0; i < s->levels; i++)
            substitute(s, &s->goals[i], subject, with);
    }
    return true;
}

void PDLayoutSolverSolve(PDLayoutSolver *s)
{
    minimize(s, s->goals, s->levels);
}

double PDLayoutSolverValue(PDLayoutSolver *s, int variable)
{
    return s->rowOf[variable] >= 0 ? s->rows[s->rowOf[variable]].constant : 0;
}

bool PDLayoutSolverIsSettled(PDLayoutSolver *s, int variable)
{
    return s->rowOf[variable] >= 0 && s->rows[s->rowOf[variable]].count == 0;
}
