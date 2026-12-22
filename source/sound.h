// sound.h
// short menu sounds, made in code so there are no audio files
#ifndef SOUND_H
#define SOUND_H

typedef enum { SND_MOVE, SND_SELECT, SND_BACK, SND_HIT, SND_COUNT } SoundId;

void sound_init(void);
void sound_play(SoundId id);
void sound_end(void);

#endif
