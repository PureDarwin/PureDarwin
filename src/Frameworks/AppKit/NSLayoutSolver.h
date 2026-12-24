// NSLayoutSolver.h - linear constraints with priorities, solved exactly
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifndef PD_LAYOUT_HIDDEN
#define PD_LAYOUT_HIDDEN __attribute__((visibility("hidden")))
#endif

typedef struct PDLayoutSolver PDLayoutSolver;

typedef struct {
    int variable;
    double coefficient;
} PDLayoutTerm;

typedef enum { PDLayoutLessOrEqual = -1, PDLayoutEqual = 0, PDLayoutGreaterOrEqual = 1 } PDLayoutRelation;

PD_LAYOUT_HIDDEN PDLayoutSolver *PDLayoutSolverCreate(void);
PD_LAYOUT_HIDDEN void PDLayoutSolverFree(PDLayoutSolver *solver);
PD_LAYOUT_HIDDEN int PDLayoutSolverAddVariable(PDLayoutSolver *solver);

// sum of the terms + constant (relation) 0. A priority of 1000 must hold: false when it contradicts
// the ones before it, it is left out then. Anything lower is kept as well as the higher ones allow
PD_LAYOUT_HIDDEN bool PDLayoutSolverAdd(PDLayoutSolver *solver, const PDLayoutTerm *terms, size_t count, double constant, PDLayoutRelation relation, float priority);
// the constraints that must hold leave the variable only one value
PD_LAYOUT_HIDDEN bool PDLayoutSolverIsSettled(PDLayoutSolver *solver, int variable);
PD_LAYOUT_HIDDEN void PDLayoutSolverSolve(PDLayoutSolver *solver);
PD_LAYOUT_HIDDEN double PDLayoutSolverValue(PDLayoutSolver *solver, int variable);
