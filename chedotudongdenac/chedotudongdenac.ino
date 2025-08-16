#include <LiquidCrystal_I2C.h>
#include <BH1750.h>
#include <Wire.h>
#include <TimerOne.h>
#define I2C_ADDRESS 0x27

LiquidCrystal_I2C lcd(I2C_ADDRESS, 16, 2);
//ACS712_05B

float tong;
float I;
float I_TB;

int BH1750address = 0x23;
BH1750 lightMeter;
const uint8_t zero = 2;
const uint8_t triac = 4;
const uint16_t time = 800;

uint16_t time1 = 500;
uint16_t time2 = 500; // Thêm giá trị time2 cho chế độ tự động
uint16_t phantram = 0;
int y = 0;
int i = 0;
int nutnhan = 7;
int nutnhanAuto = 3; // Sử dụng D3 cho ngắt
bool autoMode = false; // Cờ để kiểm soát chế độ tự động
bool lastButtonState1 = LOW; // Mặc định HIGH vì sử dụng INPUT_PULLUP
bool lastButtonState2 = LOW; // Mặc định HIGH vì sử dụng INPUT_PULLUP
int dieuchinh[] = {500, 8000, 6600, 4300};
int thutu[] = {0, 35, 70, 100};
bool lcdUpdated = false; // Biến để theo dõi trạng thái cập nhật LCD
bool lcdUpdated1 = false; // Biến để theo dõi trạng thái cập nhật LCD
volatile bool newAmp; // Cờ để kiểm tra có giá trị mới
int se = 0;
bool hasPrinted6 = false; // Biến kiểm tra xem đã in số 6 chưa
int lastIValue; 
void setup() {
  Serial.begin(115200);

  pinMode(triac, OUTPUT);
  attachInterrupt(digitalPinToInterrupt(zero), zerocross, RISING);

  pinMode(nutnhan, INPUT_PULLUP); // Nút điều khiển bằng tay (D6)
  pinMode(nutnhanAuto, INPUT); // Khai báo nút nhấn tự động cho D3

  

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Level : ");
  lcd.setCursor(0, 1);
  lcd.print("Auto  : ");

  Wire.begin();
  lightMeter.begin();
     

Timer1.initialize(5000000); // Khởi tạo TimerOne với khoảng thời gian 1 giây (1.000.000 microseconds)
    Timer1.attachInterrupt(timerISR); // Đính kèm hàm xử lý ngắt vào TimerOne
  
}

void loop() {


if(lcdUpdated)
    { if(!lcdUpdated1){
      lcd.clear();
      lcd.setCursor(0, 0); // Đặt con trỏ tại dòng đầu tiên, cột đầu tiên
      lcd.print("It's broken!");
      lcd.setCursor(0, 1); // Đặt con trỏ tại dòng thu hai, cột đầu tiên
      lcd.print("Hurry up! fix it!");

      lcdUpdated1 = true;
    } 
  } else{lcdUpdated1 = false;}
  // Nếu chưa in số 6 thì mới in giá trị của i
  if (!hasPrinted6) {
      if (Serial.available() > 0) {
   String lenh1 = Serial.readStringUntil('\n');
    lenh1.trim();
     // Xử lý các lệnh từ Serial
     autoMode = false;
    if (lenh1 == "0") {
        i = 0;
    } else if (lenh1 >= "1" && lenh1 <= "3") { // Kiểm tra "1", "2", "3"
        i = lenh1.toInt(); // Chuyển thành số nguyên
        time1 = dieuchinh[i];
    } else if (lenh1 == "4") { // Chế độ tự động
        autoMode = true;
    }
 // Cập nhật màn hình LCD

    lcd.setCursor(0, 0);
    lcd.print("Level : ");
     lcd.setCursor(8, 0);
    lcd.print("      "); // Xóa trạng thái
    lcd.setCursor(11, 0);
    lcd.print(i);

    lcd.setCursor(0, 1);
    lcd.print("Auto  : ");
    lcd.setCursor(8, 1);
    lcd.print("           "); // Xóa trạng thái
    lcd.setCursor(11, 1);
    lcd.print(autoMode ? "ON" : "OFF");
    
  }
  
       if(autoMode){
        float lux = lightMeter.readLightLevel();
        time2 = map(lux, 0, 4000, 4300, 8500);
       }
    int Rnutnhan2 = digitalRead(nutnhanAuto); // Đọc trạng thái nút nhấn
    if (Rnutnhan2 == HIGH && lastButtonState2 == LOW) {  // Nút được nhấn
    autoMode = true;
    float lux = lightMeter.readLightLevel();
    
     // Điều chỉnh time2 theo giá trị lux
       Serial.println("4");
      lcd.setCursor(11, 1);
        lcd.print("   ");
        lcd.setCursor(11, 1);
        lcd.print("ON");

  }
  lastButtonState2 = Rnutnhan2;  
    int Rnutnhan = digitalRead(nutnhan);
if (Rnutnhan == HIGH && lastButtonState1 == LOW) {
  i = (i + 1) % 4; // Thay đổi giá trị của i
  autoMode = false; // Tắt chế độ tự động
  time1 = dieuchinh[i]; // Cập nhật giá trị điều chỉnh
  
  // In giá trị độ sáng hiện tại chỉ khi có sự thay đổi
    Serial.println(i); // In giá trị i
    lcd.setCursor(0, 0);
    lcd.print("        ");
    lcd.setCursor(0, 0);
    lcd.print("Level : ");
    lcd.setCursor(0, 1);
    lcd.print("Auto  : ");
    lcd.setCursor(8, 0);
    lcd.print("              ");
    lcd.setCursor(11, 0);
    lcd.print(i);
    lcd.setCursor(8, 1);
    lcd.print("              ");
    lcd.setCursor(11, 1);
    lcd.print("OFF");

    
}

lastButtonState1 = Rnutnhan;  // Cập nhật trạng thái nút nhấn
  }
}

// Điều khiển triac theo chế độ hiện tại
void zerocross() {
  if (autoMode) {
    delayMicroseconds(time2); // Sử dụng time2 nếu ở chế độ tự động
    digitalWrite(triac, HIGH);
  delayMicroseconds(time);
  digitalWrite(triac, LOW);
  } else {
    delayMicroseconds(time1); // Sử dụng time1 nếu ở chế độ điều khiển thủ công
    if (i==0){
       digitalWrite(triac, LOW);
    }else {
    digitalWrite(triac, HIGH);
  delayMicroseconds(time);
  digitalWrite(triac, LOW);
    }
  }
}

// Hàm ngắt cho timer
void timerISR() {

  I = analogRead(A0);
   I_TB = (I*5)/1023;
        

   if ( I_TB <= 2.52 && I_TB >= 2.49  && (i == 1 || i == 2 || i == 3  || autoMode == true)) {
      if (!hasPrinted6) { // Nếu chưa in số 6
         Serial.println("6"); // In số 6
        
         hasPrinted6 = true; // Đánh dấu đã in số 6
      }
      newAmp = true; // Cập nhật trạng thái newAmp để xác nhận điều kiện
        
    lcdUpdated = true;
   } else {
    lcdUpdated = false;
       // Chỉ reset hasPrinted6 khi điều kiện không còn thỏa mãn
         hasPrinted6 = false;
         newAmp = false;
        
      }
   
}