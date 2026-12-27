/* Start menu, buttons and the oscilloscope screen. */
#ifndef UI_H_
#define UI_H_

/* Shows the start menu and runs the chosen screen. Never returns. */
void ui_run(void);

/* One Bode sweep drawn on the screen (lives in main.c). */
void bode_run(void);

#endif /* UI_H_ */
