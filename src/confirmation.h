#ifndef PDC_CONFIRMATION_H
#define PDC_CONFIRMATION_H
#include <stdbool.h>
/* The alert result and the current checkbox must agree. The enabled state
   of a button during sheet dismissal is not evidence of user consent. */
typedef enum { REVIEW_CANCELLED, REVIEW_REJECTED, REVIEW_TESTED, REVIEW_APPROVED } ReviewResult;
static inline ReviewResult review_result(bool test, bool writeSelected, bool confirmed,
                                        bool stillChecked, bool validLiveSession) {
    if(!writeSelected) return REVIEW_CANCELLED;
    if(!confirmed || !stillChecked) return REVIEW_REJECTED;
    if(test) return REVIEW_TESTED;
    return validLiveSession ? REVIEW_APPROVED : REVIEW_REJECTED;
}
#endif
