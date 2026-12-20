#include "stream_effects.h"
#include <string.h>

const StreamLabel stream_labels[FX_COUNT] = {
    [FX_HURRICANE] = {"hurricane", "Hurricane", "Furacão"},
    [FX_METEORS] = {"meteor-traffic", "Meteors + traffic", "Meteoros e trânsito"},
    [FX_VORTEX] = {"vortex", "Black hole", "Buraco negro"},
    [FX_PLANE] = {"plane", "Spawn Dodo", "Criar avião Dodo"},
    [FX_WATER] = {"water", "Flood", "Inundar"},
    [FX_DOG] = {"dog", "Turn into a dog", "Vira cachorro"},
    [FX_CLEAR] = {"clear", "Clear effect", "Encerrar efeito"}
};

StreamId stream_find(const char *id)
{
    if (id)
        for (int i = 1; i < FX_COUNT; ++i)
            if (!strcmp(stream_labels[i].id, id)) return (StreamId)i;
    return FX_NONE;
}
